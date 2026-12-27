// SkeletonX.h: interface for the CSkeletonX class.
//
//////////////////////////////////////////////////////////////////////

#ifndef SkeletonXH
#define SkeletonXH
#pragma once

#include "SkeletonCustom.h"
#include "SkeletonXVertRender.h"
#include "SkinnedVertexCache.h"
#include <atomic>
#include <memory>

// refs
class CKinematics;
class Fvisual;
class CBackend;
struct SkinnedCaster;
struct SVS;
struct FSlideWindow;
namespace skin_once { struct Use; struct Request; }

//.#pragma pack(push,4)

struct SEnumVerticesCallback;

class CSkeletonX
{
protected:
	enum { vertRenderFVF = D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_TEX1 };

	enum { RM_SKINNING_SOFT, RM_SINGLE, RM_SKINNING_1B, RM_SKINNING_2B, RM_SKINNING_3B, RM_SKINNING_4B };

	CKinematics* Parent; // setted up by parent
	ref_smem<vertBoned1W> Vertices1W; // shared
	ref_smem<vertBoned2W> Vertices2W; // shared
	ref_smem<vertBoned3W> Vertices3W; // shared
	ref_smem<vertBoned4W> Vertices4W; // shared
	ref_smem<u16> BonesUsed; // actual bones which have influence on vertices

	u16 RenderMode;
	u16 ChildIDX;

	// render-mode specifics
	union
	{
		struct
		{
			// soft-skinning only
			u32 cache_DiscardID;
			u32 cache_vCount;
			u32 cache_vOffset;
		};

		u32 RMS_boneid; // single-bone-rendering
		u32 RMS_bonecount; // skinning, maximal bone ID
	};

	void _Copy(CSkeletonX* V);
	void _Render_soft(CBackend& cmd_list, ref_geom& hGeom, u32 vCount, u32 iOffset, u32 pCount);
	// indices: another list for the same vertices
	// once: r2_lamp_skin_once, see SkinOnce.h
	void _Render(CBackend& cmd_list, ref_geom& hGeom, u32 vCount, u32 iOffset, u32 pCount, u32 phase,
	             ID3DIndexBuffer* indices = nullptr, skin_once::Use* once = nullptr);
#if RENDER == R_R4
	std::shared_ptr<SkinnedCaster> Caster; // shared, null for a mesh that is always drawn in full
	void _Load_caster(u32 index_first, u32 index_count);
	// Draws the shadow with a shorter list, nowhere farther than error (metres) from the mesh; false: nothing drawn.
	// most: the triangles the list may have at most
	bool _Render_caster(CBackend& cmd_list, ref_geom& hGeom, float error, u32 most, u32 phase,
	                    skin_once::Use* once = nullptr);

	// r2_lamp_skin_once. All vertices of the mesh; 0: never skinned once
	u32 OnceVertices = 0;
	// Every level of detail takes only the first vertices of the mesh, as many as it says
	bool OncePrefix = false;
	// Under the lock of the skeleton: where the places of this body lie in the buffer of the frame OnceStamp, which
	// shader made them and from which pose. OnceJob is skin_once::NoJob if they are not there
	u32 OnceStamp = 0;
	u32 OncePose = 0;
	u32 OnceJob = 0;
	u32 OnceOffset = 0;
	u32 OnceCount = 0; // the first vertices that are there
	SVS* OnceVS = nullptr;
	// What the draws of the frame OnceStamp asked for so far: the vertices they would skin the old way, together,
	// and the most first vertices one of them needs. The next frame decides with it
	u32 OnceAsked = 0;
	u32 OnceNeed = 0;
	// How the last draw went. Read without the lock, to set the right shaders before the draw
	std::atomic<bool> OnceKept{ false };
	void _Once_request(skin_once::Request& request, const skin_once::Use& once, ref_geom& hGeom, u32 pose, u32 bone_count,
	                   u32 count);
	bool _Once_claim(const skin_once::Use& once, ref_geom& hGeom, u32 pose, u32 bone_count, u32 asked, u32 need);
	// True if every window uses only its first vertices
	bool _Once_first(const FSlideWindow* windows, u32 count);
#endif
	void _Load(const char* N, IReader* data, u32& dwVertCount);

	virtual void _Load_hw(Fvisual& V, void* data) = 0;
	virtual void _CollectBoneFaces(Fvisual* V, u32 iBase, u32 iCount) = 0;

	void _FillVerticesSoft1W(const Fmatrix& view, CSkeletonWallmark& wm, const Fvector& normal, float size,
	                         u16* indices, CBoneData::FacesVec& faces);
	void _FillVerticesSoft2W(const Fmatrix& view, CSkeletonWallmark& wm, const Fvector& normal, float size,
	                         u16* indices, CBoneData::FacesVec& faces);
	void _FillVerticesSoft3W(const Fmatrix& view, CSkeletonWallmark& wm, const Fvector& normal, float size,
	                         u16* indices, CBoneData::FacesVec& faces);
	void _FillVerticesSoft4W(const Fmatrix& view, CSkeletonWallmark& wm, const Fvector& normal, float size,
	                         u16* indices, CBoneData::FacesVec& faces);

	virtual void _FillVerticesHW1W(const Fmatrix& view, CSkeletonWallmark& wm, const Fvector& normal, float size,
	                               Fvisual* V, u16* indices, CBoneData::FacesVec& faces) =0;
	virtual void _FillVerticesHW2W(const Fmatrix& view, CSkeletonWallmark& wm, const Fvector& normal, float size,
	                               Fvisual* V, u16* indices, CBoneData::FacesVec& faces) =0;
	virtual void _FillVerticesHW3W(const Fmatrix& view, CSkeletonWallmark& wm, const Fvector& normal, float size,
	                               Fvisual* V, u16* indices, CBoneData::FacesVec& faces) =0;
	virtual void _FillVerticesHW4W(const Fmatrix& view, CSkeletonWallmark& wm, const Fvector& normal, float size,
	                               Fvisual* V, u16* indices, CBoneData::FacesVec& faces) =0;
	virtual void _FillVertices(const Fmatrix& view, CSkeletonWallmark& wm, const Fvector& normal, float size,
	                           Fvisual* V, u16 bone_id, u32 iBase, u32 iCount) =0;

	BOOL _PickBoneSoft1W(IKinematics::pick_result& r, float range, const Fvector& S, const Fvector& D, u16* indices,
	                     CBoneData::FacesVec& faces);
	BOOL _PickBoneSoft2W(IKinematics::pick_result& r, float range, const Fvector& S, const Fvector& D, u16* indices,
	                     CBoneData::FacesVec& faces);
	BOOL _PickBoneSoft3W(IKinematics::pick_result& r, float range, const Fvector& S, const Fvector& D, u16* indices,
	                     CBoneData::FacesVec& faces);
	BOOL _PickBoneSoft4W(IKinematics::pick_result& r, float range, const Fvector& S, const Fvector& D, u16* indices,
	                     CBoneData::FacesVec& faces);

	virtual BOOL _PickBoneHW1W(IKinematics::pick_result& r, float range, const Fvector& S, const Fvector& D, Fvisual* V,
	                           u16* indices, CBoneData::FacesVec& faces) =0;
	virtual BOOL _PickBoneHW2W(IKinematics::pick_result& r, float range, const Fvector& S, const Fvector& D, Fvisual* V,
	                           u16* indices, CBoneData::FacesVec& faces) =0;
	virtual BOOL _PickBoneHW3W(IKinematics::pick_result& r, float range, const Fvector& S, const Fvector& D, Fvisual* V,
	                           u16* indices, CBoneData::FacesVec& faces) =0;
	virtual BOOL _PickBoneHW4W(IKinematics::pick_result& r, float range, const Fvector& S, const Fvector& D, Fvisual* V,
	                           u16* indices, CBoneData::FacesVec& faces) =0;

	virtual BOOL _PickBone(IKinematics::pick_result& r, float range, const Fvector& S, const Fvector& D, Fvisual* V,
	                       u16 bone_id, u32 iBase, u32 iCount) =0;
public:
	BOOL has_visible_bones();
	bool uses_software_skinning() const { return RenderMode == RM_SKINNING_SOFT; }
#if RENDER == R_R4
	// r2_lamp_skin_once: skinned by the graphics card, with a vertex buffer of its own
	bool once_ready() const { return OnceVertices && RenderMode >= RM_SKINNING_1B && RenderMode <= RM_SKINNING_4B; }
	bool once_kept() const { return OnceKept.load(std::memory_order_relaxed); }
#endif

	//--DSR-- SilencerOverheat_start
	BOOL has_bone_id(u16 bone_id)
	{
		for (u32 it = 0; it < BonesUsed.size(); it++)
			if (BonesUsed[it] == bone_id)
			{
				return TRUE;
			}
		return FALSE;
	}
	//--DSR-- SilencerOverheat_end

	CSkeletonX()
	{
		Parent = 0;
		ChildIDX = u16(-1);
	}

	virtual void SetParent(CKinematics* K) { Parent = K; }
	virtual void AfterLoad(CKinematics* parent, u16 child_idx) =0;
	virtual void EnumBoneVertices(SEnumVerticesCallback& C, u16 bone_id) =0;
	virtual BOOL PickBone(IKinematics::pick_result& r, float dist, const Fvector& start, const Fvector& dir,
	                      u16 bone_id) =0;
	virtual void FillVertices(const Fmatrix& view, CSkeletonWallmark& wm, const Fvector& normal, float size,
	                          u16 bone_id) =0;

#if defined(USE_DX10) || defined(USE_DX11)
protected:
	void _DuplicateIndices(const char* N, IReader* data);

	//	Index buffer replica since we can't read from index buffer in DX10
	ref_smem<u16> m_Indices;
#endif	//	USE_DX10
};

// Of the calling thread, for one walk over the faces of a bone; begin() is done
SkinnedVertexCache<Fvector>& begin_skinned_vertices();

template <typename T_vertex, typename T_buffer>
BOOL pick_bone(T_buffer vertices, CKinematics* Parent, IKinematics::pick_result& r, float dist, const Fvector& S,
               const Fvector& D, u16* indices, CBoneData::FacesVec& faces)
{
	if (faces.empty())
		return FALSE;

	SkinnedVertexCache<Fvector>& skinned = begin_skinned_vertices();
	for (CBoneData::FacesVecIt it = faces.begin(); it != faces.end(); it++)
	{
		u32 idx = (*it) * 3;
		for (u32 k = 0; k < 3; k++)
		{
			const u16 index = indices[idx + k];
			r.tri[k] = skinned.get(index, [&](Fvector& p)
			{
				T_vertex& vert = vertices[index];
				get_pos_bones(vert, p, Parent);
			});
		}
		float u, v;
		r.dist = flt_max;
		if (CDB::TestRayTri(S, D, r.tri, u, v, r.dist, true) && (r.dist < dist))
		{
			r.normal.mknormal(r.tri[0], r.tri[1], r.tri[2]);
			return TRUE;
		};
	}
	return FALSE;
}

#if defined(USE_DX10) || defined(USE_DX11)
template <typename T>
BOOL pick_bone(CKinematics* Parent, IKinematics::pick_result& r, float dist, const Fvector& S, const Fvector& D,
               Fvisual* V, u16* indices, CBoneData::FacesVec& faces)
{
	VERIFY(!"Not implemented");
	return FALSE;
}
#else	USE_DX10
template <typename T>
BOOL pick_bone(CKinematics* Parent, IKinematics::pick_result& r, float dist, const Fvector& S, const Fvector& D,
               Fvisual* V, u16* indices, CBoneData::FacesVec& faces)
{
	T* vertices;
	CHK_DX(V->p_rm_Vertices->Lock(V->vBase,V->vCount,(void**)&vertices,D3DLOCK_READONLY));
	bool intersect = !!pick_bone<T, T*>(vertices, Parent, r, dist, S, D, indices, faces);
	CHK_DX(V->p_rm_Vertices->Unlock());
	return intersect;
}
#endif	//	USE_DX10

#endif // SkeletonXH
