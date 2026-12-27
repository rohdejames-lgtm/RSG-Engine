// WallmarksEngine.cpp: implementation of the CWallmarksEngine class.
//
//////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "WallmarksEngine.h"
#include <limits>

#include "../../xrEngine/xr_object.h"
#include "../../xrEngine/x_ray.h"
#include "../../xrEngine/GameFont.h"
#include "SkeletonCustom.h"

float wallmark_range_static = 100.f;
float wallmark_range_skeleton = 50.f;

namespace WallmarksEngine
{
    struct wm_slot
    {
        typedef CWallmarksEngine::StaticWMVec StaticWMVec;
        typedef CWallmarksEngine::StaticWMSectorMap StaticWMSectorMap;
        ref_shader shader;
        StaticWMSectorMap static_items;
        xr_vector<intrusive_ptr<CSkeletonWallmark>> skeleton_items;
        // r2_wallmarks_when_due: no mark of static_items ends before this time; kept with every setting
        float static_due = std::numeric_limits<float>::max();
        // r2_body_marks_wait: skeleton_items are looked through again at this time; kept with every setting
        float skeleton_next = 0.f;

        void static_added(CWallmarksEngine::static_wallmark* W)
        {
            if (W->TimeEnd() != -1.f)
                static_due = _min(static_due, W->TimeStart() + W->TimeEnd());
        }

        wm_slot(ref_shader sh)
        {
            shader = sh;
            skeleton_items.reserve(256);
        }
    };
}

// #include "xr_effsun.h"

constexpr const float W_DIST_FADE = 15.f;
constexpr const float W_DIST_FADE_SQR = W_DIST_FADE * W_DIST_FADE;
constexpr const float I_DIST_FADE_SQR = 1.f / W_DIST_FADE_SQR;
constexpr const int MAX_TRIS = 1024 * 16;
// r2_body_marks_wait: seconds between two looks for marks on bodies whose time is over
constexpr const float body_marks_wait = 0.5f;

IC bool operator ==(const CWallmarksEngine::wm_slot* slot, const ref_shader& shader) { return slot->shader == shader; }

CWallmarksEngine::wm_slot* CWallmarksEngine::FindSlot(ref_shader shader)
{
    auto it = std::find(marks.begin(), marks.end(), shader);
    return (it != marks.end()) ? *it : 0;
}

CWallmarksEngine::wm_slot* CWallmarksEngine::AppendSlot(ref_shader shader)
{
    marks.push_back(xr_new<wm_slot>(shader));
    // each shader at its own time, not all in one frame
    marks.back()->skeleton_next = RDEVICE.fTimeGlobal + body_marks_wait * float(marks.size() % 8) / 8.f;
    return marks.back();
}

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////

CWallmarksEngine::CWallmarksEngine()
#ifdef PROFILE_CRITICAL_SECTIONS
    :lock(MUTEX_PROFILE_ID(CWallmarksEngine)), build_lock(MUTEX_PROFILE_ID(CWallmarksEngine build))
#endif // PROFILE_CRITICAL_SECTIONS
{
    hGeom.create(FVF::F_LIT, dxRenderDeviceRender::Instance().Vertex.Buffer(), NULL);
}

CWallmarksEngine::~CWallmarksEngine()
{
    clear();
    hGeom.destroy();
#if RENDER == R_R4
    release_direct();
#endif
}

void CWallmarksEngine::clear()
{
#if RENDER == R_R4
    FinishGather();
#endif
    {
        for (auto p_it = marks.begin(); p_it != marks.end(); p_it++)
        {
            for (auto& [sector, static_vec] : (*p_it)->static_items)
            {
                for (auto m_it = static_vec.begin(); m_it != static_vec.end(); m_it++)
                    static_wm_destroy(*m_it);
            }
			
			xr_delete(*p_it);
		}
		marks.clear();
	}
	{
		for (u32 it = 0; it < static_pool.size(); it++)
			xr_delete(static_pool[it]);
		static_pool.clear();
	}
}

// allocate
CWallmarksEngine::static_wallmark* CWallmarksEngine::static_wm_allocate()
{
	static_wallmark* W = 0;
	if (static_pool.empty()) W = xr_new<static_wallmark>();
	else
	{
		W = static_pool.back();
		static_pool.pop_back();
	}

	W->m_fTimeStart = RDEVICE.fTimeGlobal;
	W->m_fTimeEnd = ps_r__WallmarkTTL * 15.f;
	W->verts.clear();
	W->index.clear();
	return W;
}

// destroy
void CWallmarksEngine::static_wm_destroy(CWallmarksEngine::static_wallmark* W)
{
	static_pool.push_back(W);
}

// render
// writes vertices [first, first + count) of the mark
void CWallmarksEngine::static_wm_render(CWallmarksEngine::static_wallmark* W, FVF::LIT* & V, u32 first, u32 count)
{
	float a = W->TimeEnd() == -1.f ? 0.f : (RDEVICE.fTimeGlobal - W->TimeStart()) / W->TimeEnd();
	int aC = iFloor(a * 255.f);
	clamp(aC, 0, 255);
	u32 C = color_rgba(128, 128, 128, aC);
	FVF::LIT* S = W->verts.data() + first;
	FVF::LIT* E = S + count;
	for (; S != E; S++, V++)
	{
		V->p.set(S->p);
		V->color = C;
		V->t.set(S->t);
	}
}

// the same for the chosen vertices of the mark
void CWallmarksEngine::static_wm_render_corners(static_wallmark* W, FVF::LIT* V, const u16* corners, u32 count)
{
	float a = W->TimeEnd() == -1.f ? 0.f : (RDEVICE.fTimeGlobal - W->TimeStart()) / W->TimeEnd();
	int aC = iFloor(a * 255.f);
	clamp(aC, 0, 255);
	const u32 C = color_rgba(128, 128, 128, aC);
	const FVF::LIT* verts = W->verts.data();
	for (u32 i = 0; i < count; i++, V++)
	{
		const FVF::LIT& S = verts[corners[i]];
		V->p.set(S.p);
		V->color = C;
		V->t.set(S.t);
	}
}

//--------------------------------------------------------------------------------
void CWallmarksEngine::RecurseTri(u32 t, Fmatrix& mView, CWallmarksEngine::static_wallmark& W)
{
	CDB::TRI* T = sml_collector.getT() + t;
	if (T->dummy) return;
	T->dummy = 0xffffffff;

	// Some vars
	u32* v_ids = T->verts;
	Fvector* v_data = sml_collector.getV();
	sml_poly_src.clear();
	sml_poly_src.push_back(v_data[v_ids[0]]);
	sml_poly_src.push_back(v_data[v_ids[1]]);
	sml_poly_src.push_back(v_data[v_ids[2]]);
	sml_poly_dest.clear();

	sPoly* P = sml_clipper.ClipPoly(sml_poly_src, sml_poly_dest);

	//. todo
	// uv_gen = mView * []
	// UV = pos*uv_gen

	if (P)
	{
		// Create vertices and triangulate poly (tri-fan style triangulation)
		FVF::LIT V0, V1, V2;
		Fvector UV;

		mView.transform_tiny(UV, (*P)[0]);
		V0.set((*P)[0], 0, (1 + UV.x) * .5f, (1 - UV.y) * .5f);
		mView.transform_tiny(UV, (*P)[1]);
		V1.set((*P)[1], 0, (1 + UV.x) * .5f, (1 - UV.y) * .5f);

		for (u32 i = 2; i < P->size(); i++)
		{
			mView.transform_tiny(UV, (*P)[i]);
			V2.set((*P)[i], 0, (1 + UV.x) * .5f, (1 - UV.y) * .5f);
			W.verts.push_back(V0);
			W.verts.push_back(V1);
			W.verts.push_back(V2);
			V1 = V2;
		}

		// recurse
		for (u32 i = 0; i < 3; i++)
		{
			u32 adj = sml_adjacency[3 * t + i];
			if (0xffffffff == adj) continue;
			CDB::TRI* SML = sml_collector.getT() + adj;
			v_ids = SML->verts;

			Fvector test_normal;
			test_normal.mknormal(v_data[v_ids[0]], v_data[v_ids[1]], v_data[v_ids[2]]);
			float cosa = test_normal.dotproduct(sml_normal);
			if (cosa < 0.034899f) continue; // cos(88)
			RecurseTri(adj, mView, W);
		}
	}
}

void CWallmarksEngine::BuildMatrix(Fmatrix& mView, float invsz, const Fvector& from)
{
	// build projection
	Fmatrix mScale;
	Fvector at, up, right, y;
	at.sub(from, sml_normal);
	y.set(0, 1, 0);
	if (_abs(sml_normal.y) > .99f) y.set(1, 0, 0);
	right.crossproduct(y, sml_normal);
	up.crossproduct(sml_normal, right);
	mView.build_camera(from, at, up);
	mScale.scale(invsz, invsz, invsz);
	mView.mulA_43(mScale);
}

// demonized: add user defined rotation to wallmark
void CWallmarksEngine::AddWallmark_internal(CDB::TRI* pTri, const Fvector* pVerts, const Fvector& contact_point,
                                            ref_shader hShader, float sz, float ttl, float rotation)
{
	// query for polygons in bounding box
	// calculate adjacency
    Fbox bb_query;
    Fvector bbc, bbd;
    bb_query.set(contact_point, contact_point);
    bb_query.grow(sz * 2.5f);
    bb_query.get_CD(bbc, bbd);
    xrc.box_options(CDB::OPT_FULL_TEST);
    xrc.box_query(g_pGameLevel->ObjectSpace.GetStaticModel(), bbc, bbd);
    u32 triCount = xrc.r_count();
    if (0 == triCount)
        return;

    u32 real_tcnt = triCount + 1u;
    CDB::TRI* tris = g_pGameLevel->ObjectSpace.GetStaticTris();
    sml_collector.clear();
    sml_collector.reserve(real_tcnt);
    sml_collector.add_face_packed_D(pVerts[pTri->verts[0]], pVerts[pTri->verts[1]], pVerts[pTri->verts[2]], 0);
    for (u32 t = 0; t < triCount; t++)
    {
        CDB::TRI* T = tris + xrc.r_begin()[t].id;
        if (T == pTri) continue;
        sml_collector.add_face_packed_D(pVerts[T->verts[0]], pVerts[T->verts[1]], pVerts[T->verts[2]], 0);
    }
    sml_collector.calc_adjacency(sml_adjacency);

	// calc face normal
	Fvector N;
	N.mknormal(pVerts[pTri->verts[0]], pVerts[pTri->verts[1]], pVerts[pTri->verts[2]]);
	sml_normal.set(N);

	// build 3D ortho-frustum
	Fmatrix mView, mRot;
	BuildMatrix(mView, 1 / sz, contact_point);
	mRot.rotateZ(deg2rad(rotation));
	mView.mulA_43(mRot);
	sml_clipper.CreateFromMatrix(mView,FRUSTUM_P_LRTB);

	// create wallmark
	static_wallmark* W;
	{
		xrCriticalSectionGuard g(lock);
		W = static_wm_allocate();
	}
	if (ttl) W->m_fTimeEnd = ttl;
	W->verts.reserve(real_tcnt * 3);
	RecurseTri(0, mView, *W);

	// calc sphere
	if (W->verts.size() < 3)
	{
		xrCriticalSectionGuard g(lock);
		static_wm_destroy(W);
		return;
	}
	else
	{
		Fbox bb;
		bb.invalidate();

		FVF::LIT* I = &*W->verts.begin();
		FVF::LIT* E = &*W->verts.end();
		for (; I != E; I++) bb.modify(I->p);
		bb.getsphere(W->bounds.P, W->bounds.R);
	}

    IRender_Sector* S = RImplementation.detectLastSector(W->bounds.P);

	//	if (W->bounds.R < 1.f)	
	{
		xrCriticalSectionGuard g(lock);
		// search if similar wallmark exists
		wm_slot* slot = FindSlot(hShader);
		if (slot)
		{
            StaticWMVec& sector_items = slot->static_items[S];
			auto it = sector_items.begin();
            auto end = sector_items.end();
			for (; it != end; it++)
			{
				static_wallmark* wm = *it;
				if (wm->bounds.P.similar(W->bounds.P, 0.02f))
				{
					// replace
#if RENDER == R_R4
					finish_parts(); // the old one may be in this frame's list
#endif
					static_wm_destroy(wm);
					*it = W;
					slot->static_added(W);
					return;
				}
			}
		}
		else
		{
			slot = AppendSlot(hShader);
		}

		// no similar - register _new_
		slot->static_items[S].push_back(W);
		slot->static_added(W);

	}
	//else
	//{
	//	static_wm_destroy(W);
	//}
}

void CWallmarksEngine::AddWallmark_internal(CDB::TRI* pTri, const Fvector* pVerts, const Fvector& contact_point,
	ref_shader hShader, float sz, float ttl, bool random_rotation)
{
	AddWallmark_internal(pTri, pVerts, contact_point, hShader, sz, ttl, random_rotation ? ::Random.randF(-20.f, 20.f) : 0.f);
}

extern int ps_r2_mt_wallmarks;
extern int ps_r2_mt_wallmarks_parts;
extern int ps_r2_wallmarks_direct;
extern int ps_r2_wallmarks_indexed;
extern int ps_r2_wallmarks_seen_bodies;
BOOL r_wallmarks_static = TRUE;
BOOL r_wallmarks_dynamic = TRUE;
void CWallmarksEngine::AddStaticWallmark(CDB::TRI* pTri, const Fvector* pVerts, const Fvector& contact_point,
                                         ref_shader hShader, float sz, float ttl, bool ignore_opt, bool random_rotation)
{
	AddStaticWallmark(pTri, pVerts, contact_point, hShader, sz, ttl, ignore_opt, random_rotation ? ::Random.randF(-20.f, 20.f) : 0.f);
}

void CWallmarksEngine::AddStaticWallmark(CDB::TRI* pTri, const Fvector* pVerts, const Fvector& contact_point,
	ref_shader hShader, float sz, float ttl, bool ignore_opt, float rotation)
{
    if (!r_wallmarks_static)
        return;

	// Physics may add wallmarks in parallel with rendering
	xrCriticalSectionGuard build(build_lock);
	if (ps_r2_mt_wallmarks)
	{
		// Only the steps that touch the lists take the lock, so drawing does not wait for a mark being cut
		AddWallmark_internal(pTri, pVerts, contact_point, hShader, sz, ttl, rotation);
		return;
	}
	xrCriticalSectionGuard g(lock);
	AddWallmark_internal(pTri, pVerts, contact_point, hShader, sz, ttl, rotation);
}

void CWallmarksEngine::AddSkeletonWallmark(const Fmatrix* xf, CKinematics* obj, ref_shader& sh, const Fvector& start,
                                           const Fvector& dir, float size, float ttl, bool ignore_opt)
{
    if (!r_wallmarks_dynamic)
        return;

	VERIFY(obj&&xf&&(size>EPS_L));
	obj->AddWallmark(xf, start, dir, sh, size, ttl);
}

void CWallmarksEngine::AddSkeletonWallmark(intrusive_ptr<CSkeletonWallmark> wm)
{
    if (!r_wallmarks_dynamic)
        return;

	lock.Enter			();
	// search if similar wallmark exists
	wm_slot* slot		= FindSlot	(wm->Shader());
	if (0==slot) slot	= AppendSlot(wm->Shader());
	// no similar - register _new_
	slot->skeleton_items.push_back(wm);
#ifdef	DEBUG
	wm->used_in_render	= Device.dwFrame;
#endif
	lock.Leave			();
}

extern float r_ssaDISCARD;
ICF void BeginStream(ref_geom hGeom, u32& w_offset, FVF::LIT*& w_verts, FVF::LIT*& w_start)
{
	PROF_EVENT("BeginStream", PROF_CAT(VFX));
	w_offset = 0;
	w_verts = (FVF::LIT*)dxRenderDeviceRender::Instance().Vertex.Lock(MAX_TRIS * 3, hGeom->vb_stride, w_offset);
	w_start = w_verts;
}

ICF void FlushStream(ref_geom hGeom, ref_shader shader, u32& w_offset, FVF::LIT*& w_verts, FVF::LIT*& w_start,
                     BOOL bSuppressCull)
{
	PROF_EVENT("FlushStream", PROF_CAT(VFX));
	u32 w_count = u32(w_verts - w_start);
	dxRenderDeviceRender::Instance().Vertex.Unlock(w_count, hGeom->vb_stride);
	if (w_count)
	{
		RCache.set_Shader(shader);
		RCache.set_Geometry(hGeom);
		if (bSuppressCull) RCache.set_CullMode(CULL_NONE);
		RCache.Render(D3DPT_TRIANGLELIST, w_offset, w_count / 3);
		if (bSuppressCull) RCache.set_CullMode(CULL_CCW);
		Device.Statistic->RenderDUMP_WMT_Count += w_count / 3;
	}
}

void CWallmarksEngine::RemoveSkeletonWallmarksFromObject(CKinematics* obj)
{
    xrCriticalSectionGuard g(lock);
#if RENDER == R_R4
    finish_parts(); // its marks and bones may be in this frame's list
#endif
    for (wm_slot* slot : marks)
    {
        slot->skeleton_items.erase(std::remove_if
        (
            slot->skeleton_items.begin(),
            slot->skeleton_items.end(),
            [obj](const intrusive_ptr<CSkeletonWallmark>& wm) { return wm && wm->Parent() == obj; }
        ),
        slot->skeleton_items.end()
        );
    }
}

extern int ps_r2_wallmarks_when_due;
extern int ps_r2_body_marks_wait;

// demonized: Remove expired wallmarks before rendering
void CWallmarksEngine::UpdateWallmarks()
{
    if (marks.empty())
        return;

    // Toggle the lock if update is going to be in a separate thread
    // xrCriticalSectionGuard g(lock);
    for (wm_slot* slot : marks)
    {
        // static wallmarks. A mark lives for minutes, so the lists are walked only when the first one is due: the same
        // sum and the same compare as below, so every mark goes in the same frame as before.
        const bool walk = !ps_r2_wallmarks_when_due || RDEVICE.fTimeGlobal > slot->static_due;
        float due = std::numeric_limits<float>::max();
        for (auto it_sect = slot->static_items.begin(); walk && it_sect != slot->static_items.end();)
        {
            auto& [sector, static_vec] = *it_sect;

            for (u32 i = 0; i < static_vec.size();)
            {
                static_wallmark* W = static_vec[i];

                if (W->TimeEnd() != -1.f && RDEVICE.fTimeGlobal > (W->TimeStart() + W->TimeEnd()))
                {
                    static_wm_destroy(W);
                    static_vec[i] = static_vec.back();
                    static_vec.pop_back();
                    continue;
                }

                if (W->TimeEnd() != -1.f)
                    due = _min(due, W->TimeStart() + W->TimeEnd());
                i++;
            }

            if (static_vec.empty())
            {
                it_sect = slot->static_items.erase(it_sect);
                continue;
            }

            ++it_sect;
        }
        if (walk)
            slot->static_due = due;

        // dynamic wallmarks. r2_body_marks_wait: a mark on a body fades until its time is over and is drawn fully
        // faded after that (wallmark_color), a replaced one is not drawn at all, and a body that goes takes its marks
        // out itself (RemoveSkeletonWallmarksFromObject). So the list is looked through twice a second, not in every
        // frame. At once if the clock went back. The next time is the old one moved on by whole waits, so each
        // slot keeps the part of the half second it was given in AppendSlot, also after a long frame, a pause or
        // a clock that went back; worked out, not counted, so a long pause costs nothing.
        const float now = RDEVICE.fTimeGlobal;
        if (ps_r2_body_marks_wait && now < slot->skeleton_next && slot->skeleton_next <= now + 2 * body_marks_wait)
            continue;
        {
            float next = slot->skeleton_next
                + body_marks_wait * (floorf((now - slot->skeleton_next) / body_marks_wait) + 1.f);
            if (!(next > now && next <= now + body_marks_wait))
                next = now + body_marks_wait; // rounding at a far time, or no number at all
            slot->skeleton_next = next;
        }
        slot->skeleton_items.erase(
            std::remove_if(
                slot->skeleton_items.begin(),
                slot->skeleton_items.end(),
                [](const intrusive_ptr<CSkeletonWallmark>& wm)
                {
                    if (wm->m_Replaced)
                        return true; // its body does not know it any more and may be gone
                    if (wm->TimeEnd() == -1.f || RDEVICE.fTimeGlobal <= (wm->TimeStart() + wm->TimeEnd()))
                        return false;
                    wm->Parent()->ForgetWallmark(*wm);
                    return true;
                }
            ),
            slot->skeleton_items.end()
        );
    }
}

float r_wallmarks_ssa_k = 0.5f;

// Straight into the vertex stream, drawn at every flush
class CWallmarksEngine::StreamSink
{
	ref_geom& geom;
	u32 offset = 0;

public:
	explicit StreamSink(ref_geom& G) : geom(G) {}
	void begin(FVF::LIT*& verts, FVF::LIT*& start) { BeginStream(geom, offset, verts, start); }
	void flush(ref_shader& shader, FVF::LIT*& verts, FVF::LIT*& start, BOOL suppress_cull)
	{
		FlushStream(geom, shader, offset, verts, start, suppress_cull);
	}
};

#if RENDER == R_R4
// Into plain memory. The batches end where StreamSink would have drawn
class CWallmarksEngine::MemorySink
{
	CWallmarksEngine& owner;
	u32 used = 0;

public:
	explicit MemorySink(CWallmarksEngine& E) : owner(E) { owner.batches.clear(); }
	void begin(FVF::LIT*& verts, FVF::LIT*& start)
	{
		if (owner.gathered.size() < used + MAX_TRIS * 3)
			owner.gathered.resize(used + MAX_TRIS * 3);
		verts = start = owner.gathered.data() + used;
	}
	void flush(ref_shader& shader, FVF::LIT*& verts, FVF::LIT*& start, BOOL suppress_cull)
	{
		const u32 count = u32(verts - start);
		if (!count)
			return;
		owner.batches.push_back({ shader, used, count, suppress_cull });
		used += count;
	}
};
#endif

// Writes the marks into a sink as they come
template <typename Sink>
class CWallmarksEngine::MarkWriter
{
    static constexpr u32 max_verts = MAX_TRIS * 3;

    CWallmarksEngine& owner;
    Sink& sink;
    ref_shader* shader = nullptr;
    FVF::LIT* w_verts = nullptr;
    FVF::LIT* w_start = nullptr;

    void flush(BOOL suppress_cull)
    {
        owner.stat_work += u32(w_verts - w_start);
        sink.flush(*shader, w_verts, w_start, suppress_cull);
    }

    // A mark can have more vertices than one lock (static marks are uncapped and can reach 22k
    // triangles on dense geometry), so write it in chunks that fit, flushing between them.
    template <typename Write>
    void write_bounded(u32 total, BOOL suppress_cull, Write&& write)
    {
        for (u32 first = 0; first < total;)
        {
            const u32 count = _min(total - first, max_verts);
            if (u32(w_verts - w_start) + count > max_verts)
            {
                flush(suppress_cull);
                sink.begin(w_verts, w_start);
                continue;
            }
            if (!write(first, count))
                return;
            first += count;
        }
    }

public:
    MarkWriter(CWallmarksEngine& E, Sink& S) : owner(E), sink(S) {}

    void begin(ref_shader& S)
    {
        shader = &S;
        sink.begin(w_verts, w_start);
    }

    void end(BOOL suppress_cull) { flush(suppress_cull); }

    void add(static_wallmark* W)
    {
        write_bounded(u32(W->verts.size()), FALSE, [&](u32 first, u32 count)
        {
            owner.static_wm_render(W, w_verts, first, count);
            return true;
        });
    }

    void add(const intrusive_ptr<CSkeletonWallmark>& W)
    {
        write_bounded(W->VCount(), TRUE, [&](u32 first, u32 count)
        {
            FVF::LIT* w_save = w_verts;
            try
            {
                W->Parent()->RenderWallmark(W, w_verts, first / 3, count / 3);
            }
            catch (...)
            {
                Msg("! Failed to render dynamic wallmark");
                w_verts = w_save;
                return false;
            }
            return true;
        });
    }
};

#if RENDER == R_R4
// Writes nothing: notes which vertices of which mark go where, cut into jobs of about the same size
class CWallmarksEngine::MarkPlanner
{
    static constexpr u32 job_verts = 682 * 3; // whole triangles

    CWallmarksEngine& owner;
    ref_shader* shader = nullptr;
    u32 batch_first = 0;
    u32 job_used = job_verts; // the first mark opens the first job

    void add(static_wallmark* fixed, CSkeletonWallmark* skinned, u32 total)
    {
        for (u32 first = 0; first < total;)
        {
            if (job_used == job_verts)
            {
                owner.parts.push_back({ u32(owner.pieces.size()), 0, used });
                job_used = 0;
            }
            const u32 count = _min(total - first, job_verts - job_used);
            owner.pieces.push_back({ fixed, skinned, first, count });
            owner.parts.back().pieces++;
            first += count;
            job_used += count;
            used += count;
        }
    }

public:
    u32 used = 0;

    explicit MarkPlanner(CWallmarksEngine& E) : owner(E)
    {
        owner.batches.clear();
        owner.pieces.clear();
        owner.parts.clear();
    }

    void begin(ref_shader& S)
    {
        shader = &S;
        batch_first = used;
    }

    void end(BOOL suppress_cull)
    {
        const u32 count = used - batch_first;
        owner.stat_work += count;
        if (count)
            owner.batches.push_back({ *shader, batch_first, count, suppress_cull });
    }

    void add(static_wallmark* W) { add(W, nullptr, u32(W->verts.size())); }
    void add(const intrusive_ptr<CSkeletonWallmark>& W) { add(nullptr, W.get(), W->VCount()); }
};

// The same with every different corner of a mark once and indices for its triangles, in the same order.
// A mark stays in one job, and a batch ends where 16 bits do
class CWallmarksEngine::IndexedPlanner
{
    static constexpr u32 job_verts = 682 * 3; // whole triangles

    CWallmarksEngine& owner;
    ref_shader* shader = nullptr;
    u32 batch_first = 0; // index
    u32 batch_base = 0; // vertex
    u32 job_used = job_verts; // the first mark opens the first job

    void close(BOOL suppress_cull)
    {
        const u32 count = used_indices - batch_first;
        if (count)
            owner.batches.push_back({ *shader, batch_first, count, suppress_cull, batch_base, used - batch_base });
        batch_first = used_indices;
        batch_base = used;
    }

    void place(static_wallmark* fixed, CSkeletonWallmark* skinned, u32 first, u32 count,
               const WallmarkIndex* index, u32 indices, BOOL suppress_cull)
    {
        if (used - batch_base + count > WallmarkIndex::max_corners)
            close(suppress_cull);
        if (job_used >= job_verts)
        {
            owner.parts.push_back({ u32(owner.pieces.size()), 0, used, used_indices });
            job_used = 0;
        }
        owner.pieces.push_back({ fixed, skinned, first, count, index, indices, used - batch_base });
        owner.parts.back().pieces++;
        job_used += count;
        used += count;
        used_indices += indices;
    }

    void add(static_wallmark* fixed, CSkeletonWallmark* skinned, u32 total, const WallmarkIndex& index,
             BOOL suppress_cull)
    {
        owner.stat_work += total;
        if (!index.corners.empty())
        {
            place(fixed, skinned, 0, u32(index.corners.size()), &index, total, suppress_cull);
            return;
        }
        for (u32 first = 0; first < total;)
        {
            const u32 count = _min(total - first, job_verts);
            place(fixed, skinned, first, count, nullptr, count, suppress_cull);
            first += count;
        }
    }

public:
    u32 used = 0;
    u32 used_indices = 0;

    explicit IndexedPlanner(CWallmarksEngine& E) : owner(E)
    {
        owner.batches.clear();
        owner.pieces.clear();
        owner.parts.clear();
    }

    void begin(ref_shader& S) { shader = &S; }
    void end(BOOL suppress_cull) { close(suppress_cull); }

    void add(static_wallmark* W)
    {
        const u32 total = u32(W->verts.size());
        if (!W->index.built)
        {
            const FVF::LIT* verts = W->verts.data();
            W->index.build(total, owner.index_table,
                [verts](u32 i) { return WallmarkIndex::hash_bytes(&verts[i].p, 3); },
                [verts](u32 a, u32 b)
                {
                    return !memcmp(&verts[a].p, &verts[b].p, sizeof(verts[a].p)) &&
                        !memcmp(&verts[a].t, &verts[b].t, sizeof(verts[a].t));
                });
        }
        add(W, nullptr, total, W->index, FALSE);
    }

    void add(const intrusive_ptr<CSkeletonWallmark>& W)
    {
        const u32 total = W->VCount();
        if (!W->m_Index.built)
        {
            const CSkeletonWallmark::WMFace* faces = W->m_Faces.data();
            W->m_Index.build(total, owner.index_table,
                [faces](u32 i) { return WallmarkIndex::hash_bytes(&faces[i / 3].vert[i % 3], 3); },
                [faces](u32 a, u32 b)
                {
                    const CSkeletonWallmark::WMFace& A = faces[a / 3];
                    const CSkeletonWallmark::WMFace& B = faces[b / 3];
                    const u32 i = a % 3, k = b % 3;
                    return !memcmp(&A.vert[i], &B.vert[k], sizeof(A.vert[i])) &&
                        !memcmp(&A.uv[i], &B.uv[k], sizeof(A.uv[i])) &&
                        !memcmp(A.bone_id[i], B.bone_id[k], sizeof(A.bone_id[i])) &&
                        !memcmp(A.weight[i], B.weight[k], sizeof(A.weight[i]));
                });
        }
        add(nullptr, W.get(), total, W->m_Index, TRUE);
    }
};
#endif

// Culls the marks and hands the visible ones to out, in the order they are drawn. Under lock
template <typename Out>
void CWallmarksEngine::visit_visible(Out& out)
{
    stat_static = stat_skeleton = stat_work = 0;
    if ((!r_wallmarks_static && !r_wallmarks_dynamic) || marks.empty())
        return;

    const float ssaCLIP = r_ssaDISCARD * r_wallmarks_ssa_k;

    for (int i = 0; i < marks.size(); i++)
    {
        wm_slot* slot = marks[i];
        bool static_empty = !r_wallmarks_static || slot->static_items.empty();
        bool skeleton_empty = !r_wallmarks_dynamic || slot->skeleton_items.empty();
        if (static_empty && skeleton_empty)
            continue;

        out.begin(slot->shader);

        // static wallmarks
        if (!static_empty)
        {
            PROF_EVENT("STATIC_WALLMARKS", PROF_CAT(VFX));
            for (auto& [sector, static_vec] : slot->static_items)
            {
                if (!RImplementation.GMBase.is_sector_visible(static_cast<CSector*>(sector)))
                    continue;

                stat_work += u32(static_vec.size());
                for (int j = 0; j < static_vec.size(); j++)
                {
                    static_wallmark* W = static_vec[j];
                    if (!RImplementation.ViewBase.testSphere_dirty(W->bounds.P, W->bounds.R))
                        continue;

                    stat_static++;
                    float dst = Device.vCameraPosition.distance_to_sqr(W->bounds.P);
                    float ssa = W->bounds.R * W->bounds.R / dst;
                    if (ssa >= ssaCLIP)
                        out.add(W);
                }
            }

            if (!skeleton_empty)
            {
                // Flush stream
                out.end(FALSE); //. remove line if !(suppress cull needed)
                out.begin(slot->shader);
            }
        }

        // dynamic wallmarks
        if (!skeleton_empty)
        {
            PROF_EVENT("DYNAMIC_WALLMARKS", PROF_CAT(VFX));
            stat_work += u32(slot->skeleton_items.size());
            for (int j = 0; j < slot->skeleton_items.size(); j++)
            {
                const intrusive_ptr<CSkeletonWallmark>& W = slot->skeleton_items[j];
                if (!W || W->m_Replaced) continue;

#ifdef DEBUG
                if (W->used_in_render != Device.dwFrame)
                {
                    Log("W->used_in_render", W->used_in_render);
                    Log("Device.dwFrame", Device.dwFrame);
                    VERIFY(W->used_in_render == Device.dwFrame);
                }
#endif

#if RENDER == R_R4
                if (ps_r2_wallmarks_seen_bodies && !W->Parent()->SeenLately())
                    continue; // nothing to stick to
#endif
                W->Parent()->PlaceWallmark(*W); // the body has moved since
                if (!RImplementation.ViewBase.testSphere_dirty(W->m_Bounds.P, W->m_Bounds.R))
                    continue;

                stat_skeleton++;
                float dst = Device.vCameraPosition.distance_to_sqr(W->m_Bounds.P);
                float ssa = W->m_Bounds.R * W->m_Bounds.R / dst;
                if (ssa < ssaCLIP)
                    continue;

                out.add(W);

#ifdef	DEBUG
                W->used_in_render = u32(-1);
#endif
            }
        }

        // Flush stream
        out.end(!skeleton_empty);
    }
}

template <typename Sink>
void CWallmarksEngine::write_visible(Sink& sink)
{
    xrCriticalSectionGuard g(lock); // Physics may add wallmarks in parallel with rendering
    MarkWriter<Sink> writer(*this, sink);
    visit_visible(writer);
}

#if RENDER == R_R4
void CWallmarksEngine::StartGather()
{
	// Few marks are quicker written than handed out. stat_work is the last frame's
	constexpr u32 MinWork = 4096;
	if (!ps_r2_mt_wallmarks || stat_work < MinWork)
		return;
	FinishGather(); // of a frame that did not get as far as Render()
	gather_job.reset(1);
	gather_started = true;
	gather_in_parts = ps_r2_mt_wallmarks_parts != 0;
	if (gather_in_parts && ps_r2_wallmarks_direct)
		map_direct();
	gather_task.run([this, caller = GetCurrentThreadId()]
	{
		if (caller != GetCurrentThreadId()) { PROF_THREAD("X-Ray PPL Thread") }
		PROF_EVENT("Wallmarks: gather", PROF_CAT(VFX));
		bool planned = false;
		gather_job.work([this, &planned](u32)
		{
			if (gather_in_parts)
			{
				plan_parts();
				planned = true;
				return;
			}
			MemorySink sink(*this);
			write_visible(sink);
		});
		// Only the thread that made the list goes on with it: if the main thread is making it, part_jobs may
		// just be reset, and the main thread calls helpers of its own
		if (planned)
			work_parts();
	});
}

// Finds the visible marks and calls helpers for the vertices, which are most of the work
void CWallmarksEngine::plan_parts()
{
	PROF_EVENT("Wallmarks: plan", PROF_CAT(VFX));
	constexpr u32 max_helpers = 3;
	{
		xrCriticalSectionGuard g(lock);
		parts_indexed = false;
		if (direct_mapped && index_mapped)
		{
			IndexedPlanner planner(*this);
			visit_visible(planner);
			direct_wanted = planner.used;
			index_wanted = planner.used_indices;
			parts_indexed = planner.used <= direct_capacity && planner.used_indices <= index_capacity;
			parts_direct = parts_indexed;
		}
		if (!parts_indexed)
		{
			MarkPlanner planner(*this);
			visit_visible(planner);
			if (!index_mapped) // else as long as the indexed list wants it
				direct_wanted = planner.used;
			parts_direct = direct_mapped && planner.used <= direct_capacity;
			if (!parts_direct && gathered.size() < planner.used)
				gathered.resize(planner.used + planner.used / 2);
		}
		parts_target = parts_direct ? direct_mapped : gathered.data();
		part_jobs.reset(u32(parts.size()));
	}
	for (u32 i = 1; i < parts.size() && i <= max_helpers; i++)
		gather_task.run([this, caller = GetCurrentThreadId()]
		{
			if (caller != GetCurrentThreadId()) { PROF_THREAD("X-Ray PPL Thread") }
			work_parts();
		});
}

void CWallmarksEngine::work_parts()
{
	PROF_EVENT("Wallmarks: write", PROF_CAT(VFX));
	part_jobs.work([this](u32 part) { write_part(part); });
}

// Takes no lock: whoever takes a mark or its body away calls finish_parts() first
void CWallmarksEngine::write_part(u32 part)
{
	const Part& P = parts[part];
	FVF::LIT* verts = parts_target + P.first;
	u16* indices = parts_indexed ? index_mapped + P.first_index : nullptr;
	for (u32 i = P.first_piece; i < P.first_piece + P.pieces; i++)
	{
		const Piece& piece = pieces[i];
		FVF::LIT* const end = verts + piece.count;
		const u16* const corners = piece.index ? piece.index->corners.data() : nullptr;
		if (indices)
		{
			for (u32 k = 0; k < piece.indices; k++)
				indices[k] = u16(piece.base + (piece.index ? piece.index->triangles[k] : k));
			indices += piece.indices;
		}
		if (piece.fixed && corners)
			static_wm_render_corners(piece.fixed, verts, corners, piece.count);
		else if (piece.fixed)
			static_wm_render(piece.fixed, verts, piece.first, piece.count);
		else
		{
			FVF::LIT* const start = verts;
			try
			{
				const intrusive_ptr<CSkeletonWallmark> mark(piece.skinned);
				if (corners)
					mark->Parent()->RenderWallmarkCorners(mark, verts, corners, piece.count);
				else
					mark->Parent()->RenderWallmark(mark, verts, piece.first / 3, piece.count / 3);
			}
			catch (...)
			{
				Msg("! Failed to render dynamic wallmark");
				verts = start;
			}
			// The place is given out already: triangles without area where nothing was written
			if (verts != end)
				ZeroMemory(verts, u32(end - verts) * sizeof(FVF::LIT));
		}
		verts = end;
	}
}

// Every part is written after this. From the last one, as the workers come from the first
void CWallmarksEngine::finish_parts()
{
	for (u32 i = part_jobs.size(); i-- > 0;)
		if (part_jobs.claim(i))
		{
			write_part(i);
			part_jobs.finish(i);
		}
	for (u32 i = 0; i < part_jobs.size(); i++)
		part_jobs.wait(i);
}

// Render thread. The buffer stays mapped until every part is written, so it is not the shared stream,
// which others map and draw from meanwhile. It is as long as the last frame wanted, and half more
void CWallmarksEngine::map_direct()
{
	if (direct_capacity < direct_wanted || !direct_buffer)
	{
		release_direct();
		const u32 capacity = _max(direct_wanted + direct_wanted / 2, u32(MAX_TRIS * 3));
		D3D_BUFFER_DESC desc;
		ZeroMemory(&desc, sizeof(desc));
		desc.ByteWidth = capacity * sizeof(FVF::LIT);
		desc.Usage = D3D_USAGE_DYNAMIC;
		desc.BindFlags = D3D_BIND_VERTEX_BUFFER;
		desc.CPUAccessFlags = D3D_CPU_ACCESS_WRITE;
		if (FAILED(HW.pDevice->CreateBuffer(&desc, 0, &direct_buffer)))
		{
			direct_buffer = nullptr;
			return; // through plain memory
		}
		HW.stats_manager.increment_stats_vb(direct_buffer);
		direct_capacity = capacity;
		direct_geom.create(FVF::F_LIT, direct_buffer, NULL);
	}
	D3D11_MAPPED_SUBRESOURCE mapped;
	if (SUCCEEDED(HW.get_context(CHW::IMM_CTX_ID)->Map(direct_buffer, 0, D3D_MAP_WRITE_DISCARD, 0, &mapped)))
		direct_mapped = (FVF::LIT*)mapped.pData;
	if (direct_mapped && ps_r2_wallmarks_indexed)
		map_indices();
}

// As map_direct(). Without it the marks are written as with r2_wallmarks_indexed 0
void CWallmarksEngine::map_indices()
{
	if (index_capacity < index_wanted || !index_buffer)
	{
		if (index_buffer)
		{
			HW.stats_manager.decrement_stats_ib(index_buffer);
			_RELEASE(index_buffer);
		}
		const u32 capacity = _max(index_wanted + index_wanted / 2, u32(MAX_TRIS * 3));
		D3D_BUFFER_DESC desc;
		ZeroMemory(&desc, sizeof(desc));
		desc.ByteWidth = capacity * sizeof(u16);
		desc.Usage = D3D_USAGE_DYNAMIC;
		desc.BindFlags = D3D_BIND_INDEX_BUFFER;
		desc.CPUAccessFlags = D3D_CPU_ACCESS_WRITE;
		if (FAILED(HW.pDevice->CreateBuffer(&desc, 0, &index_buffer)))
		{
			index_buffer = nullptr;
			index_capacity = 0;
			return;
		}
		HW.stats_manager.increment_stats_ib(index_buffer);
		index_capacity = capacity;
		index_geom.create(FVF::F_LIT, direct_buffer, index_buffer);
	}
	D3D11_MAPPED_SUBRESOURCE mapped;
	if (SUCCEEDED(HW.get_context(CHW::IMM_CTX_ID)->Map(index_buffer, 0, D3D_MAP_WRITE_DISCARD, 0, &mapped)))
		index_mapped = (u16*)mapped.pData;
}

void CWallmarksEngine::unmap_direct()
{
	if (index_mapped)
	{
		HW.get_context(CHW::IMM_CTX_ID)->Unmap(index_buffer, 0);
		index_mapped = nullptr;
	}
	if (!direct_mapped)
		return;
	HW.get_context(CHW::IMM_CTX_ID)->Unmap(direct_buffer, 0);
	direct_mapped = nullptr;
}

void CWallmarksEngine::release_direct()
{
	unmap_direct();
	direct_geom.destroy();
	direct_capacity = 0;
	index_geom.destroy();
	index_capacity = 0;
	if (index_buffer)
	{
		HW.stats_manager.decrement_stats_ib(index_buffer);
		_RELEASE(index_buffer);
	}
	if (!direct_buffer)
		return;
	HW.stats_manager.decrement_stats_vb(direct_buffer);
	_RELEASE(direct_buffer);
}

void CWallmarksEngine::draw_direct()
{
	unmap_direct();
	for (Batch& batch : batches)
	{
		RCache.set_Shader(batch.shader);
		RCache.set_Geometry(parts_indexed ? index_geom : direct_geom);
		if (batch.suppress_cull) RCache.set_CullMode(CULL_NONE);
		if (parts_indexed)
			RCache.Render(D3DPT_TRIANGLELIST, batch.base, 0, batch.verts, batch.first, batch.count / 3);
		else
			RCache.Render(D3DPT_TRIANGLELIST, batch.first, batch.count / 3);
		if (batch.suppress_cull) RCache.set_CullMode(CULL_CCW);
		Device.Statistic->RenderDUMP_WMT_Count += batch.count / 3;
	}
	batches.clear();
}

void CWallmarksEngine::FinishParts()
{
	xrCriticalSectionGuard g(lock);
	finish_parts();
}

void CWallmarksEngine::draw_gathered()
{
	for (Batch& batch : batches)
		for (u32 first = 0; first < batch.count;)
		{
			// A batch written in parts can be longer than one lock
			const u32 count = _min(batch.count - first, u32(MAX_TRIS * 3));
			u32 offset;
			FVF::LIT* start = (FVF::LIT*)dxRenderDeviceRender::Instance().Vertex.Lock(count, hGeom->vb_stride, offset);
			CopyMemory(start, gathered.data() + batch.first + first, count * sizeof(FVF::LIT));
			FVF::LIT* verts = start + count;
			FlushStream(hGeom, batch.shader, offset, verts, start, batch.suppress_cull);
			first += count;
		}
	batches.clear();
}

void CWallmarksEngine::FinishGather()
{
	if (!gather_started)
		return;
	gather_job.cancel();
	gather_task.wait();
	gather_started = false;
	if (gather_in_parts)
	{
		// Nobody may touch the marks of this frame any more
		xrCriticalSectionGuard g(lock);
		part_jobs.reset(0);
		unmap_direct(); // not drawn, or did not fit
	}
}
#endif

void CWallmarksEngine::Render()
{
	CBackend& cmd_list = RImplementation.get_imm_command_list();

	//	if (marks.empty())			return;
	// Projection and xform
	Fmatrix project = Device.mProject;
	project._43 -= ps_r__WallmarkSHIFT;
	cmd_list.set_xform_world(Fidentity);
	cmd_list.set_xform_project(project);

	Fvector mViewPos;
	mViewPos.mad(Device.vCameraPosition, Device.vCameraDirection, ps_r__WallmarkSHIFT_V);
	Fmatrix view;
	view.build_camera_dir(mViewPos, Device.vCameraDirection, Device.vCameraTop);
	cmd_list.set_xform_view(view);

	Device.Statistic->RenderDUMP_WM.Begin();
	Device.Statistic->RenderDUMP_WMS_Count = 0;
	Device.Statistic->RenderDUMP_WMD_Count = 0;
	Device.Statistic->RenderDUMP_WMT_Count = 0;

#if RENDER == R_R4
	if (gather_started && gather_in_parts)
	{
		if (gather_job.claim(0)) // not begun by a worker yet
		{
			plan_parts();
			gather_job.finish(0);
		}
		else
		{
			PROF_EVENT("Wallmarks: wait for plan", PROF_CAT(Wait));
			gather_job.wait(0);
		}
		{
			PROF_EVENT("Wallmarks: finish parts", PROF_CAT(VFX));
			finish_parts();
		}
		if (parts_direct)
			draw_direct();
		else
			draw_gathered();
	}
	// Not begun by a worker yet: written here as before
	else if (gather_started && !gather_job.claim(0))
	{
		{
			PROF_EVENT("Wallmarks: wait for gather", PROF_CAT(Wait));
			gather_job.wait(0);
		}
		draw_gathered();
	}
	else
#endif
	{
		StreamSink sink(hGeom);
		write_visible(sink);
	}
#if RENDER == R_R4
	FinishGather();
#endif
	Device.Statistic->RenderDUMP_WMS_Count = stat_static;
	Device.Statistic->RenderDUMP_WMD_Count = stat_skeleton;

	// Level-wmarks
	RImplementation.GMBase.r_dsgraph_render_wmarks();
	Device.Statistic->RenderDUMP_WM.End();

	cmd_list.set_xform_view(Device.mView);
	cmd_list.set_xform_project(Device.mProject);
}
