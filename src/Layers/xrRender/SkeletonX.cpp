// SkeletonX.cpp: implementation of the CSkeletonX class.
//
//////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#pragma hdrstop

#pragma warning(disable:4995)
#include <d3dx9.h>
#pragma warning(default:4995)

#ifndef _EDITOR
#include	"../../xrEngine/Render.h"
#else
	#include "../../Include/xrAPI/xrAPI.h"
#endif

#include "SkeletonX.h"
#include "SkeletonCustom.h"
#include "../../xrEngine/fmesh.h"
#include "../../xrCPU_Pipe/xrCPU_Pipe.h"
#if RENDER == R_R4
#include "SkinnedCaster.h"
#include "SkinOnce.h"
#endif


//////////////////////////////////////////////////////////////////////
// Body Part
//////////////////////////////////////////////////////////////////////
void CSkeletonX::AfterLoad(CKinematics* parent, u16 child_idx)
{
	SetParent(parent);
	ChildIDX = child_idx;
}

void CSkeletonX::_Copy(CSkeletonX* B)
{
	Parent = NULL;
	ChildIDX = B->ChildIDX;
	Vertices1W = B->Vertices1W;
	Vertices2W = B->Vertices2W;
	Vertices3W = B->Vertices3W;
	Vertices4W = B->Vertices4W;
	BonesUsed = B->BonesUsed;

	// caution - overlapped (union)
	cache_DiscardID = B->cache_DiscardID;
	cache_vCount = B->cache_vCount;
	cache_vOffset = B->cache_vOffset;
	RenderMode = B->RenderMode;
	RMS_boneid = B->RMS_boneid;
	RMS_bonecount = B->RMS_bonecount;

#if defined(USE_DX10) || defined(USE_DX11)
	m_Indices = B->m_Indices;
#endif	//	USE_DX10
#if RENDER == R_R4
	Caster = B->Caster;
	OnceVertices = B->OnceVertices;
	OncePrefix = B->OncePrefix;
#endif
}

//////////////////////////////////////////////////////////////////////
extern int ps_r2_bones_used_only;
extern int ps_r2_prev_matrix_when_read;

#if RENDER == R_R4
void CSkeletonX::_Load_caster(u32 index_first, u32 index_count)
{
	if (RenderMode == RM_SKINNING_SOFT || index_count < 300 * 3)
		return;
	Caster = std::make_shared<SkinnedCaster>();
	Caster->vertices1W = Vertices1W;
	Caster->vertices2W = Vertices2W;
	Caster->vertices3W = Vertices3W;
	Caster->vertices4W = Vertices4W;
	Caster->indices = m_Indices;
	Caster->index_first = index_first;
	Caster->index_count = index_count;
}

void CSkeletonX::_Once_request(skin_once::Request& request, const skin_once::Use& once, ref_geom& hGeom, u32 pose,
                               u32 bone_count, u32 count)
{
	request.vs = once.vs;
	request.constants = once.constants;
	request.format = &*hGeom->dcl;
	request.vertices = hGeom->vb;
	request.stride = hGeom->vb_stride;
	request.count = count;
	// As _Render sends them
	request.rows = Parent->palette.current(Parent->bone_instances, bone_count, pose);
	request.row_count = _min(u32(RMS_bonecount), bone_count) * 3;
	request.rest_unused = ps_r2_bones_used_only && u32(RMS_bonecount) <= bone_count;
}

bool CSkeletonX::_Once_first(const FSlideWindow* windows, u32 count)
{
	const u32 size = u32(m_Indices.size());
	if (!size)
		return false;
	const u16* const indices = &m_Indices[0];
	// The windows overlap almost fully. So: the largest index of every block of 64 indices, then of every 2, 4, 8...
	// blocks. A window is then two lookups and its two edges. The table lives only during this call
	const u32 blocks = size >> 6;
	u32 levels = 1;
	while ((1u << levels) <= blocks)
		++levels;
	xr_vector<u16> largest(blocks * levels);
	for (u32 b = 0; b < blocks; ++b)
	{
		const u16* const block = indices + (b << 6);
		u16 m = 0;
		for (u32 i = 0; i < 64; ++i)
			m = _max(m, block[i]);
		largest[b] = m;
	}
	for (u32 level = 1; level < levels; ++level)
	{
		const u16* const below = &largest[(level - 1) * blocks];
		u16* const here = &largest[level * blocks];
		const u32 half = 1u << (level - 1);
		for (u32 b = 0; b + 2 * half <= blocks; ++b)
			here[b] = _max(below[b], below[b + half]);
	}
	for (u32 w = 0; w < count; ++w)
	{
		const u32 first = windows[w].offset, index_count = u32(windows[w].num_tris) * 3, vertices = windows[w].num_verts;
		if (first > size || index_count > size - first)
			return false;
		const u32 last = first + index_count;
		const u32 block_first = (first + 63) >> 6, block_last = last >> 6;
		const bool full = block_first < block_last; // a whole block lies inside
		const u32 edge_first = full ? block_first << 6 : last, edge_last = full ? block_last << 6 : last;
		for (u32 i = first; i < edge_first; ++i)
			if (indices[i] >= vertices)
				return false;
		for (u32 i = edge_last; i < last; ++i)
			if (indices[i] >= vertices)
				return false;
		if (full)
		{
			u32 level = 0;
			while ((2u << level) <= block_last - block_first)
				++level;
			const u16* const row = &largest[level * blocks];
			if (_max(row[block_first], row[block_last - (1u << level)]) >= vertices)
				return false;
		}
	}
	return true;
}

// True if this body is, or will be, in the buffer of places with the bones a draw would send now.
// asked: the vertices this draw skins the old way. need: it uses only so many first vertices of the mesh
bool CSkeletonX::_Once_claim(const skin_once::Use& once, ref_geom& hGeom, u32 pose, u32 bone_count, u32 asked, u32 need)
{
	const u32 stamp = skin_once::stamp();
	if (OnceStamp != stamp)
	{
		// The first draw of the frame decides, with what the lamps asked of this body when it was drawn last. Too
		// long ago, or never: the old way for this frame
		const bool known = stamp - OnceStamp <= 4;
		const u32 asked_before = known ? OnceAsked : 0;
		const u32 need_before = known ? OnceNeed : 0;
		OnceAsked = OnceNeed = 0;
		OnceStamp = stamp;
		OncePose = pose;
		OnceVS = once.vs;
		OnceJob = skin_once::NoJob;
		OnceCount = need_before ? _min(OnceVertices, _max(need_before, need)) : OnceVertices;
		if (skin_once::pays(asked_before, OnceCount))
		{
			// Its bones are kept for the render thread
			skin_once::Request request;
			_Once_request(request, once, hGeom, pose, bone_count, OnceCount);
			OnceJob = skin_once::add(request, OnceOffset);
		}
	}
	OnceAsked += asked;
	OnceNeed = _max(OnceNeed, need);
	// Bones that moved since then, another shader or vertices that are not there: this draw goes the old way
	return OnceJob != skin_once::NoJob && OncePose == pose && OnceVS == once.vs && need <= OnceCount;
}

bool CSkeletonX::_Render_caster(CBackend& cmd_list, ref_geom& hGeom, float error, u32 most, u32 phase,
                                skin_once::Use* once)
{
	if (!Caster)
		return false;
	// A hidden bone pulls its corners far away, which the lists do not reckon with. The first one is exact in any pose
	if (error > 0.f && RenderMode != RM_SINGLE)
		for (u32 i = 0; i < BonesUsed.size(); ++i)
			if (!Parent->LL_GetBoneVisible(BonesUsed[i]))
			{
				error = 0.f;
				break;
			}
	const caster_simplify::Level* const level = SkinnedCaster::pick(Caster, error);
	if (!level || level->triangles > most)
		return false;
	_Render(cmd_list, hGeom, level->vertices, level->offset, level->triangles, phase, Caster->ib, once);
	return true;
}
#endif

void CSkeletonX::_Render(CBackend& cmd_list, ref_geom& hGeom, u32 vCount, u32 iOffset, u32 pCount, u32 phase,
                         ID3DIndexBuffer* indices, skin_once::Use* once)
{
	cmd_list.stat.r.s_dynamic.add(vCount);
	Fmatrix W;
#if RENDER == R_R4
	u32 once_job = 0, once_offset = 0;
#endif
	{
		// For what is read from the skeleton. The draw itself uses only what is in cmd_list by then
		xrCriticalSectionGuard guard(&Parent->UCalc_Mutex);
		// Read before the matrices: a write that comes in between is packed again at the next draw
		const u32 pose = Parent->pose_number.load(std::memory_order_acquire);
		const u32 bone_count = Parent->LL_BoneCount();

#ifdef USE_DX11 //
		if (RImplementation.o.ssfx_motionvectors)
		{
			Fmatrix p_WV, p_WVP;
			if (Device.dwFrame > Parent->CurrentFrame)
			{
				// Save prev m_W and save current m_W for the next frame. Never drawn: it has not moved
				Parent->Matrix_Prev.set(Parent->CurrentFrame ? Parent->Matrix_Temp : cmd_list.xforms.m_w);
				Parent->Matrix_Temp.set(cmd_list.xforms.m_w);

				// Save current frame
				Parent->CurrentFrame = Device.dwFrame;

				// Save bone matrix to use in the next frame
				Parent->palette.next_frame(Parent->bone_instances, bone_count, pose);
			}

			// Build previous WV & WVP. r2_prev_matrix_when_read: only if the bound shader reads it; a shadow shader
			// does not, and the result went nowhere then
			R_constant* const wvp_prev = cmd_list.skinned_constants().wvp_prev;
			if (wvp_prev || !ps_r2_prev_matrix_when_read)
			{
				if (RenderMode == RM_SINGLE)
				{
					Fmatrix Bone_Prev, Bone_Rows;
					BonePalette::read(Parent->palette.previous() + RMS_boneid * 3, Bone_Rows);
					Bone_Prev.mul_43(Parent->Matrix_Prev, Bone_Rows);
					p_WV.mul_43(cmd_list.xforms.m_v_prev, Bone_Prev);
					p_WVP.mul(cmd_list.xforms.m_p_prev, p_WV);
				}
				else
				{
					// RM_SKINNING_1B ~ RM_SKINNING_4B
					p_WV.mul_43(cmd_list.xforms.m_v_prev, Parent->Matrix_Prev);
					p_WVP.mul(cmd_list.xforms.m_p_prev, p_WV);
				}

				cmd_list.set_c(wvp_prev, p_WVP); // Apply prev matrix
			}
		}
#endif

		switch (RenderMode)
		{
		case RM_SKINNING_SOFT:
			_Render_soft(cmd_list, hGeom, vCount, iOffset, pCount);
			cmd_list.stat.r.s_dynamic_sw.add(vCount);
			return;
		case RM_SINGLE:
			W.mul_43(cmd_list.xforms.m_w, Parent->LL_GetTransform_R(u16(RMS_boneid)));
			break;
		case RM_SKINNING_1B:
		case RM_SKINNING_2B:
		case RM_SKINNING_3B:
		case RM_SKINNING_4B:
			{
#if RENDER == R_R4
				if (once && once->test)
				{
					// The shader is new: the render thread tests it with this body, which is drawn the old way
					skin_once::Request request;
					_Once_request(request, *once, hGeom, pose, bone_count, OnceVertices);
					skin_once::add_test(request);
				}
				else if (once)
				{
					// A list of its own takes vertices from the whole mesh
					const u32 need = OncePrefix && !indices ? _min(vCount, OnceVertices) : OnceVertices;
					const bool kept = _Once_claim(*once, hGeom, pose, bone_count, vCount, need);
					OnceKept.store(kept, std::memory_order_relaxed);
					if (kept)
					{
						// No bones: the render thread skins it before this list is played
						once->drawn = true;
						once_job = OnceJob;
						once_offset = OnceOffset;
						break;
					}
					// Not in the buffer: the shader of the game after all
					cmd_list.set_VS(once->vs);
					cmd_list.set_Constants(once->constants);
				}
#endif
				// Transfer matrices ( current and previous )
				PROF_EVENT("SEND_MATRICES", PROF_CAT(Rendering));
				const CBackend::SkinnedConstants& known = cmd_list.skinned_constants();
				const u32 rows = _min(u32(RMS_bonecount), bone_count) * 3;
				// RMS_bonecount is the highest bone of this mesh and one more: its vertices reach no row behind it
				const bool rest_unused = ps_r2_bones_used_only && u32(RMS_bonecount) <= bone_count;
				cmd_list.set_ca_rows(known.bones, Parent->palette.current(Parent->bone_instances, bone_count, pose), rows, rest_unused);
#ifdef USE_DX11
				if ((phase == RImplementation.PHASE_NORMAL) && RImplementation.o.ssfx_motionvectors)
					cmd_list.set_ca_rows(known.bones_prev, Parent->palette.previous(), rows, rest_unused);
#endif
			}
			break;
		default:
			return;
		}
	}

	// render
	if (RM_SINGLE == RenderMode)
		cmd_list.set_xform_world(W);
#if RENDER == R_R4
	if (once && once->drawn)
		skin_once::draw(cmd_list, once_job, once_offset, indices ? indices : hGeom->ib, vCount, iOffset, pCount);
	else if (indices)
	{
		cmd_list.set_Format(&*hGeom->dcl);
		cmd_list.set_Vertices(hGeom->vb, hGeom->vb_stride);
		cmd_list.set_Indices(indices);
		cmd_list.Render(D3DPT_TRIANGLELIST, 0, 0, vCount, iOffset, pCount);
	}
	else
#endif
	{
		cmd_list.set_Geometry(hGeom);
		cmd_list.Render(D3DPT_TRIANGLELIST, 0, 0, vCount, iOffset, pCount);
	}
	switch (RenderMode)
	{
	case RM_SINGLE: cmd_list.stat.r.s_dynamic_inst.add(vCount); break;
	case RM_SKINNING_1B: cmd_list.stat.r.s_dynamic_1B.add(vCount); break;
	case RM_SKINNING_2B: cmd_list.stat.r.s_dynamic_2B.add(vCount); break;
	case RM_SKINNING_3B: cmd_list.stat.r.s_dynamic_3B.add(vCount); break;
	case RM_SKINNING_4B: cmd_list.stat.r.s_dynamic_4B.add(vCount); break;
	}
}

void CSkeletonX::_Render_soft(CBackend& cmd_list, ref_geom& hGeom, u32 vCount, u32 iOffset, u32 pCount)
{
	u32 vOffset = cache_vOffset;

	_VertexStream& _VS = dxRenderDeviceRender::Instance().Vertex;
	if (cache_DiscardID != _VS.DiscardID() || vCount != cache_vCount)
	{
		vertRender* Dest = (vertRender*)_VS.Lock(vCount, hGeom->vb_stride, vOffset);
		cache_DiscardID = _VS.DiscardID();
		cache_vCount = vCount;
		cache_vOffset = vOffset;

		RDEVICE.Statistic->RenderDUMP_SKIN.Begin();
		if (*Vertices1W)
		{
			PSGP.skin1W(
				Dest, // dest
				*Vertices1W, // source
				vCount, // count
				Parent->bone_instances // bones
			);
		}
		else if (*Vertices2W)
		{
			PSGP.skin2W(
				Dest, // dest
				*Vertices2W, // source
				vCount, // count
				Parent->bone_instances // bones
			);
		}
		else if (*Vertices3W)
		{
			PSGP.skin3W(
				Dest, // dest
				*Vertices3W, // source
				vCount, // count
				Parent->bone_instances // bones
			);
		}
		else if (*Vertices4W)
		{
			PSGP.skin4W(
				Dest, // dest
				*Vertices4W, // source
				vCount, // count
				Parent->bone_instances // bones
			);
		}
		else
			R_ASSERT2(0, "unsupported soft rendering");

		RDEVICE.Statistic->RenderDUMP_SKIN.End();
		_VS.Unlock(vCount, hGeom->vb_stride);
	}

	cmd_list.set_Geometry(hGeom);
	cmd_list.Render(D3DPT_TRIANGLELIST, vOffset, 0, vCount, iOffset, pCount);
}

void CSkeletonX::_Load(const char* N, IReader* data, u32& dwVertCount)
{
	xr_vector<u16> bids;

	// Load vertices
	R_ASSERT(data->find_chunk(OGF_VERTICES));

	//u16			hw_bones_cnt		= u16((HW.Caps.geometry.dwRegisters-22)/3);
	//	Igor: some shaders in r1 need more free constant registers
	u16 hw_bones_cnt = u16((HW.Caps.geometry.dwRegisters - 22 - 3) / 3);

#if RENDER == R_R1
	if (ps_r1_SoftwareSkinning == 1)
		hw_bones_cnt = 0;
#endif // RENDER == R_R1

	u16 sw_bones_cnt = 0;
#ifdef _EDITOR
	hw_bones_cnt					= 0;
#endif

	u32 dwVertType, size, it, crc;
	dwVertType = data->r_u32();
	dwVertCount = data->r_u32();

	RenderMode = RM_SKINNING_SOFT;
	Engine.External.SetSkinningMode();

	switch (dwVertType)
	{
	case OGF_VERTEXFORMAT_FVF_1L: // 1-Link
	case 1:
		{
			size = dwVertCount * sizeof(vertBoned1W);
			vertBoned1W* pVO = (vertBoned1W*)data->pointer();

			for (it = 0; it < dwVertCount; ++it)
			{
				const vertBoned1W& VB = pVO[it];
				u16 mid = (u16)VB.matrix;

				if (bids.end() == std::find(bids.begin(), bids.end(), mid))
					bids.push_back(mid);

				sw_bones_cnt = _max(sw_bones_cnt, mid);
			}
#ifdef _EDITOR
			// software
			crc						= crc32	(data->pointer(),size);
			Vertices1W.create		(crc,dwVertCount,(vertBoned1W*)data->pointer());
#else
			if (1 == bids.size())
			{
				// HW- single bone
				RenderMode = RM_SINGLE;
				RMS_boneid = *bids.begin();
				Engine.External.SetSkinningMode(0);
			}
			else if (sw_bones_cnt <= hw_bones_cnt)
			{
				// HW- one weight
				RenderMode = RM_SKINNING_1B;
				RMS_bonecount = sw_bones_cnt + 1;
				Engine.External.SetSkinningMode(1);
			}
			else
			{
				// software
				crc = crc32(data->pointer(), size);
				Vertices1W.create(crc, dwVertCount, (vertBoned1W*)data->pointer());
				Engine.External.SetSkinningMode();
			}
#endif
		}
		break;
	case OGF_VERTEXFORMAT_FVF_2L: // 2-Link
	case 2:
		{
			size = dwVertCount * sizeof(vertBoned2W);
			vertBoned2W* pVO = (vertBoned2W*)data->pointer();

			for (it = 0; it < dwVertCount; ++it)
			{
				const vertBoned2W& VB = pVO[it];
				sw_bones_cnt = _max(sw_bones_cnt, VB.matrix0);
				sw_bones_cnt = _max(sw_bones_cnt, VB.matrix1);

				if (bids.end() == std::find(bids.begin(), bids.end(), VB.matrix0))
					bids.push_back(VB.matrix0);

				if (bids.end() == std::find(bids.begin(), bids.end(), VB.matrix1))
					bids.push_back(VB.matrix1);
			}
			//.			R_ASSERT(sw_bones_cnt<=hw_bones_cnt);
			if (sw_bones_cnt <= hw_bones_cnt)
			{
				// HW- two weights
				RenderMode = RM_SKINNING_2B;
				RMS_bonecount = sw_bones_cnt + 1;
				Engine.External.SetSkinningMode(2);
			}
			else
			{
				// software
				crc = crc32(data->pointer(), size);
				Vertices2W.create(crc, dwVertCount, (vertBoned2W*)data->pointer());
				Engine.External.SetSkinningMode();
			}
		}
		break;
	case OGF_VERTEXFORMAT_FVF_3L: // 3-Link
	case 3:
		{
			size = dwVertCount * sizeof(vertBoned3W);
			vertBoned3W* pVO = (vertBoned3W*)data->pointer();

			for (it = 0; it < dwVertCount; ++it)
			{
				const vertBoned3W& VB = pVO[it];
				for (int i = 0; i < 3; ++i)
				{
					sw_bones_cnt = _max(sw_bones_cnt, VB.m[i]);

					if (bids.end() == std::find(bids.begin(), bids.end(), VB.m[i]))
						bids.push_back(VB.m[i]);
				}
			}
			//.			R_ASSERT(sw_bones_cnt<=hw_bones_cnt);
			if ((sw_bones_cnt <= hw_bones_cnt))
			{
				RenderMode = RM_SKINNING_3B;
				RMS_bonecount = sw_bones_cnt + 1;
				Engine.External.SetSkinningMode(3);
			}
			else
			{
				crc = crc32(data->pointer(), size);
				Vertices3W.create(crc, dwVertCount, (vertBoned3W*)data->pointer());
				Engine.External.SetSkinningMode();
			}
		}
		break;
	case OGF_VERTEXFORMAT_FVF_4L: // 4-Link
	case 4:
		{
			size = dwVertCount * sizeof(vertBoned4W);
			vertBoned4W* pVO = (vertBoned4W*)data->pointer();

			for (it = 0; it < dwVertCount; ++it)
			{
				const vertBoned4W& VB = pVO[it];

				for (int i = 0; i < 4; ++i)
				{
					sw_bones_cnt = _max(sw_bones_cnt, VB.m[i]);

					if (bids.end() == std::find(bids.begin(), bids.end(), VB.m[i]))
						bids.push_back(VB.m[i]);
				}
			}
			//.			R_ASSERT(sw_bones_cnt<=hw_bones_cnt);
			if (sw_bones_cnt <= hw_bones_cnt)
			{
				RenderMode = RM_SKINNING_4B;
				RMS_bonecount = sw_bones_cnt + 1;
				Engine.External.SetSkinningMode(4);
			}
			else
			{
				crc = crc32(data->pointer(), size);
				Vertices4W.create(crc, dwVertCount, (vertBoned4W*)data->pointer());
				Engine.External.SetSkinningMode();
			}
		}
		break;
	default:
		Debug.fatal(DEBUG_INFO, "Invalid vertex type in skinned model '%s'", N);
		break;
	}
#ifdef _EDITOR
	if (bids.size()>0)	
#else
	if (bids.size()>0)		//--DSR-- SilencerOverheat (1 -> 0). Why was 1 tho?
#endif
	{
		crc = crc32(&*bids.begin(), bids.size() * sizeof(u16));
		BonesUsed.create(crc, bids.size(), &*bids.begin());
	}
}

BOOL CSkeletonX::has_visible_bones()
{
	if (RM_SINGLE == RenderMode)
	{
		return Parent->LL_GetBoneVisible((u16)RMS_boneid);
	}

	for (u32 it = 0; it < BonesUsed.size(); it++)
		if (Parent->LL_GetBoneVisible(BonesUsed[it]))
		{
			return TRUE;
		}
	return FALSE;
}


void get_pos_bones(const vertBoned1W& v, Fvector& p, CKinematics* Parent)
{
	const Fmatrix& xform = Parent->LL_GetBoneInstance((u16)v.matrix).mRenderTransform;
	xform.transform_tiny(p, v.P);
}

void get_pos_bones(const vertBoned2W& vert, Fvector& p, CKinematics* Parent)
{
	Fvector P0, P1;

	Fmatrix& xform0 = Parent->LL_GetBoneInstance(vert.matrix0).mRenderTransform;
	Fmatrix& xform1 = Parent->LL_GetBoneInstance(vert.matrix1).mRenderTransform;
	xform0.transform_tiny(P0, vert.P);
	xform1.transform_tiny(P1, vert.P);
	p.lerp(P0, P1, vert.w);
}

void get_pos_bones(const vertBoned3W& vert, Fvector& p, CKinematics* Parent)
{
	Fmatrix& M0 = Parent->LL_GetBoneInstance(vert.m[0]).mRenderTransform;
	Fmatrix& M1 = Parent->LL_GetBoneInstance(vert.m[1]).mRenderTransform;
	Fmatrix& M2 = Parent->LL_GetBoneInstance(vert.m[2]).mRenderTransform;

	Fvector P0, P1, P2;
	M0.transform_tiny(P0, vert.P);
	P0.mul(vert.w[0]);
	M1.transform_tiny(P1, vert.P);
	P1.mul(vert.w[1]);
	M2.transform_tiny(P2, vert.P);
	P2.mul(1.0f - vert.w[0] - vert.w[1]);

	p = P0;
	p.add(P1);
	p.add(P2);
}

void get_pos_bones(const vertBoned4W& vert, Fvector& p, CKinematics* Parent)
{
	Fmatrix& M0 = Parent->LL_GetBoneInstance(vert.m[0]).mRenderTransform;
	Fmatrix& M1 = Parent->LL_GetBoneInstance(vert.m[1]).mRenderTransform;
	Fmatrix& M2 = Parent->LL_GetBoneInstance(vert.m[2]).mRenderTransform;
	Fmatrix& M3 = Parent->LL_GetBoneInstance(vert.m[3]).mRenderTransform;

	Fvector P0, P1, P2, P3;
	M0.transform_tiny(P0, vert.P);
	P0.mul(vert.w[0]);
	M1.transform_tiny(P1, vert.P);
	P1.mul(vert.w[1]);
	M2.transform_tiny(P2, vert.P);
	P2.mul(vert.w[2]);
	M3.transform_tiny(P3, vert.P);
	P3.mul(1.0f - vert.w[0] - vert.w[1] - vert.w[2]);

	p = P0;
	p.add(P1);
	p.add(P2);
	p.add(P3);
}

//-----------------------------------------------------------------------------------------------------
// Wallmarks
//-----------------------------------------------------------------------------------------------------
#include "cl_intersect.h"

BOOL CSkeletonX::_PickBoneSoft1W(IKinematics::pick_result& r, float dist, const Fvector& S, const Fvector& D,
                                 u16* indices, CBoneData::FacesVec& faces)
{
	return pick_bone<vertBoned1W>(Vertices1W, Parent, r, dist, S, D, indices, faces);
}

BOOL CSkeletonX::_PickBoneSoft2W(IKinematics::pick_result& r, float dist, const Fvector& S, const Fvector& D,
                                 u16* indices, CBoneData::FacesVec& faces)
{
	return pick_bone<vertBoned2W>(Vertices2W, Parent, r, dist, S, D, indices, faces);
}

BOOL CSkeletonX::_PickBoneSoft3W(IKinematics::pick_result& r, float dist, const Fvector& S, const Fvector& D,
                                 u16* indices, CBoneData::FacesVec& faces)
{
	return pick_bone<vertBoned3W>(Vertices3W, Parent, r, dist, S, D, indices, faces);
}

BOOL CSkeletonX::_PickBoneSoft4W(IKinematics::pick_result& r, float dist, const Fvector& S, const Fvector& D,
                                 u16* indices, CBoneData::FacesVec& faces)
{
	return pick_bone<vertBoned4W>(Vertices4W, Parent, r, dist, S, D, indices, faces);
}

/*
BOOL	CSkeletonX::_PickBoneSoft1W	(Fvector& normal, float& dist, const Fvector& S, const Fvector& D, u16* indices, CBoneData::FacesVec& faces)
{
	VERIFY				(*Vertices1W);
	bool intersect		= FALSE;
	for (CBoneData::FacesVecIt it=faces.begin(); it!=faces.end(); it++){
		Fvector			p[3];
		u32 idx			= (*it)*3;
		for (u32 k=0; k<3; k++){
			vertBoned1W& vert		= Vertices1W[indices[idx+k]];
			get_pos_bones(vert, p[k], Parent);
		}
		float u,v,range	= flt_max;
		if (CDB::TestRayTri(S,D,p,u,v,range,true)&&(range<dist)){
			normal.mknormal(p[0],p[1],p[2]);
			dist		= range;
			intersect	= TRUE;
		}
	}
	return intersect;
}

BOOL CSkeletonX::_PickBoneSoft2W	(Fvector& normal, float& dist, const Fvector& S, const Fvector& D, u16* indices, CBoneData::FacesVec& faces)
{
	VERIFY				(*Vertices2W);
	bool intersect		= FALSE;
	for (CBoneData::FacesVecIt it=faces.begin(); it!=faces.end(); it++){
		Fvector			p[3];
		u32 idx			= (*it)*3;
		for (u32 k=0; k<3; k++){
			vertBoned2W& vert		= Vertices2W[indices[idx+k]];
			get_pos_bones(vert, p[k], Parent);
		}
		float u,v,range	= flt_max;
		if (CDB::TestRayTri(S,D,p,u,v,range,true)&&(range<dist)){
			normal.mknormal(p[0],p[1],p[2]);
			dist		= range;
			intersect	= TRUE;
		}
	}
	return intersect;
}
*/
// Fill Vertices
static void set_wallmark_vertex(CSkeletonWallmark::WMFace& F, u32 k, const vertBoned1W& vert)
{
	F.bone_id[k][0] = (u16)vert.matrix;
	F.bone_id[k][1] = F.bone_id[k][0];
	F.bone_id[k][2] = F.bone_id[k][0];
	F.bone_id[k][3] = F.bone_id[k][0];
	F.weight[k][0] = 0.f;
	F.weight[k][1] = 0.f;
	F.weight[k][2] = 0.f;
	F.vert[k].set(vert.P);
}

static void set_wallmark_vertex(CSkeletonWallmark::WMFace& F, u32 k, const vertBoned2W& vert)
{
	F.bone_id[k][0] = vert.matrix0;
	F.bone_id[k][1] = vert.matrix1;
	F.bone_id[k][2] = F.bone_id[k][1];
	F.bone_id[k][3] = F.bone_id[k][1];
	F.weight[k][0] = vert.w;
	F.weight[k][1] = 0.f;
	F.weight[k][2] = 0.f;
	F.vert[k].set(vert.P);
}

static void set_wallmark_vertex(CSkeletonWallmark::WMFace& F, u32 k, const vertBoned3W& vert)
{
	F.bone_id[k][0] = vert.m[0];
	F.bone_id[k][1] = vert.m[1];
	F.bone_id[k][2] = vert.m[2];
	F.bone_id[k][3] = F.bone_id[k][2];
	F.weight[k][0] = vert.w[0];
	F.weight[k][1] = vert.w[1];
	F.weight[k][2] = 0.f;
	vert.get_pos(F.vert[k]);
}

static void set_wallmark_vertex(CSkeletonWallmark::WMFace& F, u32 k, const vertBoned4W& vert)
{
	F.bone_id[k][0] = vert.m[0];
	F.bone_id[k][1] = vert.m[1];
	F.bone_id[k][2] = vert.m[2];
	F.bone_id[k][3] = vert.m[3];
	F.weight[k][0] = vert.w[0];
	F.weight[k][1] = vert.w[1];
	F.weight[k][2] = vert.w[2];
	vert.get_pos(F.vert[k]);
}

SkinnedVertexCache<Fvector>& begin_skinned_vertices()
{
	static thread_local SkinnedVertexCache<Fvector> cache;
	cache.begin();
	return cache;
}

// The faces of one bone that lie under the mark. Most do not, so the face is written down only when it does
template <typename T_vertex>
static void fill_wallmark_faces(T_vertex* vertices, CKinematics* Parent, const Fmatrix& view, CSkeletonWallmark& wm,
                                const Fvector& normal, float size, const u16* indices, CBoneData::FacesVec& faces)
{
	if (faces.empty())
		return;

	SkinnedVertexCache<Fvector>& skinned = begin_skinned_vertices();
	for (CBoneData::FacesVecIt it = faces.begin(); it != faces.end(); it++)
	{
		Fvector p[3];
		u32 idx = (*it) * 3;
		for (u32 k = 0; k < 3; k++)
		{
			const u16 index = indices[idx + k];
			p[k] = skinned.get(index, [&](Fvector& position) { get_pos_bones(vertices[index], position, Parent); });
		}
		Fvector test_normal;
		test_normal.mknormal(p[0], p[1], p[2]);
		float cosa = test_normal.dotproduct(normal);
		if (cosa < EPS) continue;
		if (CDB::TestSphereTri(wm.ContactPoint(), size, p))
		{
			CSkeletonWallmark::WMFace F;
			Fvector UV;
			for (u32 k = 0; k < 3; k++)
			{
				set_wallmark_vertex(F, k, vertices[indices[idx + k]]);
				Fvector2& uv = F.uv[k];
				view.transform_tiny(UV, p[k]);
				uv.x = (1 + UV.x) * .5f;
				uv.y = (1 - UV.y) * .5f;
			}
			wm.m_Faces.push_back(F);
		}
	}
}

void CSkeletonX::_FillVerticesSoft1W(const Fmatrix& view, CSkeletonWallmark& wm, const Fvector& normal, float size,
                                     u16* indices, CBoneData::FacesVec& faces)
{
	VERIFY(*Vertices1W);
	fill_wallmark_faces(*Vertices1W, Parent, view, wm, normal, size, indices, faces);
}

void CSkeletonX::_FillVerticesSoft2W(const Fmatrix& view, CSkeletonWallmark& wm, const Fvector& normal, float size,
                                     u16* indices, CBoneData::FacesVec& faces)
{
	VERIFY(*Vertices2W);
	fill_wallmark_faces(*Vertices2W, Parent, view, wm, normal, size, indices, faces);
}

void CSkeletonX::_FillVerticesSoft3W(const Fmatrix& view, CSkeletonWallmark& wm, const Fvector& normal, float size,
                                     u16* indices, CBoneData::FacesVec& faces)
{
	VERIFY(*Vertices3W);
	fill_wallmark_faces(*Vertices3W, Parent, view, wm, normal, size, indices, faces);
}

void CSkeletonX::_FillVerticesSoft4W(const Fmatrix& view, CSkeletonWallmark& wm, const Fvector& normal, float size,
                                     u16* indices, CBoneData::FacesVec& faces)
{
	VERIFY(*Vertices4W);
	fill_wallmark_faces(*Vertices4W, Parent, view, wm, normal, size, indices, faces);
}

#if defined(USE_DX10) || defined(USE_DX11)
void CSkeletonX::_DuplicateIndices(const char* N, IReader* data)
{
	//	We will have trouble with container since don't know were to take readable indices
	VERIFY(!data->find_chunk(OGF_ICONTAINER));
	//	Index buffer replica since we can't read from index buffer in DX10
	//ref_smem<u16>			Indices;
	R_ASSERT(data->find_chunk(OGF_INDICES));
	u32 iCount = data->r_u32();

	u32 size = iCount * 2;
	u32 crc = crc32(data->pointer(), size);
	m_Indices.create(crc, iCount, (u16*)data->pointer());
}
#endif	//	USE_DX10
