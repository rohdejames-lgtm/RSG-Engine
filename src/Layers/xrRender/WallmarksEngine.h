// WallmarksEngine.h: interface for the CWallmarksEngine class.
//
//////////////////////////////////////////////////////////////////////
#pragma once

#include "WallmarkIndex.h"
#if RENDER == R_R4
#include "ClaimedJobs.h"
#endif

namespace WallmarksEngine
{
	struct wm_slot;
}

class CSkeletonWallmark;
class CKinematics;

class CWallmarksEngine
{
public:
	typedef WallmarksEngine::wm_slot wm_slot;

public:
	struct static_wallmark
	{
		Fsphere bounds;
		xr_vector<FVF::LIT> verts;
		float m_fTimeStart;

		float m_fTimeEnd;
		WallmarkIndex index;

		IC float TimeStart() { return m_fTimeStart; }
		IC float TimeEnd() { return m_fTimeEnd; }
	};

    typedef xr_vector<static_wallmark*> StaticWMVec;
    typedef xr_unordered_map<IRender_Sector*, StaticWMVec> StaticWMSectorMap;
    typedef xr_vector< wm_slot* > WMSlotVec;
private:
	StaticWMVec static_pool;
	WMSlotVec marks;
	ref_geom hGeom;

	Fvector sml_normal;
	CFrustum sml_clipper;
	sPoly sml_poly_dest;
	sPoly sml_poly_src;

	xrXRC xrc;
	CDB::Collector sml_collector;
	xr_vector<u32> sml_adjacency;

	xrCriticalSection lock; // marks and static_pool
	xrCriticalSection build_lock; // the sml_* scratch, taken before lock

	// Counted while the visible marks are written, shown by rs_stats
	u32 stat_static = 0;
	u32 stat_skeleton = 0;
	u32 stat_work = 0; // marks tested and vertices written
#if RENDER == R_R4
	// r2_mt_wallmarks: what a worker wrote for the render thread to draw
	struct Batch
	{
		ref_shader shader;
		u32 first;
		u32 count;
		BOOL suppress_cull;
		u32 base; // r2_wallmarks_indexed: first and count are indices, these the vertices they point to
		u32 verts;
	};
	class StreamSink;
	class MemorySink;
	xr_vector<FVF::LIT> gathered;
	xr_vector<Batch> batches;
	ClaimedJobs gather_job;
	xr_task_group gather_task;
	bool gather_started = false;

	// r2_mt_wallmarks_parts: one worker lists the visible marks, several write them
	struct Piece // of one mark, either kind
	{
		static_wallmark* fixed;
		CSkeletonWallmark* skinned;
		u32 first;
		u32 count;
		// r2_wallmarks_indexed
		const WallmarkIndex* index; // 0: every corner is a vertex of its own
		u32 indices;
		u32 base; // its first vertex, from the first one of its batch
	};
	struct Part // one job: pieces that lie one after the other
	{
		u32 first_piece;
		u32 pieces;
		u32 first; // vertex
		u32 first_index;
	};
	class MarkPlanner;
	class IndexedPlanner;
	xr_vector<Piece> pieces;
	xr_vector<Part> parts;
	ClaimedJobs part_jobs; // set up under lock
	FVF::LIT* parts_target = nullptr;
	bool gather_in_parts = false; // the switch as this frame found it

	// r2_wallmarks_direct: the parts are written where the video card reads them
	ID3DVertexBuffer* direct_buffer = nullptr;
	ref_geom direct_geom;
	FVF::LIT* direct_mapped = nullptr;
	u32 direct_capacity = 0; // vertices
	u32 direct_wanted = 0;
	bool parts_direct = false; // this frame's vertices fit

	// r2_wallmarks_indexed: a corner that several triangles share is written and read once
	ID3DIndexBuffer* index_buffer = nullptr;
	ref_geom index_geom; // direct_buffer with it
	u16* index_mapped = nullptr;
	u32 index_capacity = 0;
	u32 index_wanted = 0;
	bool parts_indexed = false; // this frame's list
	xr_vector<u16> index_table; // scratch, under lock

	void map_indices();

	void map_direct();
	void unmap_direct();
	void release_direct();
	void draw_direct();

	void plan_parts();
	void work_parts();
	void write_part(u32 part);
	void finish_parts();
	void draw_gathered();
#else
	class StreamSink;
#endif
	template <typename Sink>
	class MarkWriter;
	template <typename Out>
	void visit_visible(Out& out);
	template <typename Sink>
	void write_visible(Sink& sink);
private:
	wm_slot* FindSlot(ref_shader shader);
	wm_slot* AppendSlot(ref_shader shader);
private:
	void BuildMatrix(Fmatrix& dest, float invsz, const Fvector& from);
	void RecurseTri(u32 T, Fmatrix& mView, static_wallmark& W);
	void AddWallmark_internal(CDB::TRI* pTri, const Fvector* pVerts, const Fvector& contact_point, ref_shader hTexture, float sz, float ttl = 0.f, bool random_rotation = true);
	void AddWallmark_internal(CDB::TRI* pTri, const Fvector* pVerts, const Fvector& contact_point, ref_shader hTexture, float sz, float ttl, float rotation);

	static_wallmark* static_wm_allocate();
	void static_wm_render(static_wallmark* W, FVF::LIT* & V, u32 first, u32 count);
	void static_wm_render_corners(static_wallmark* W, FVF::LIT* V, const u16* corners, u32 count);
	void static_wm_destroy(static_wallmark* W);

	void skeleton_wm_render(intrusive_ptr<CSkeletonWallmark>, FVF::LIT* & V);
public:
	CWallmarksEngine();
	~CWallmarksEngine();
	// edit wallmarks
	void AddStaticWallmark(CDB::TRI* pTri, const Fvector* pVerts, const Fvector& contact_point, ref_shader hTexture, float sz, float ttl = 0.f, bool ignore_opt = false, bool random_rotation = true);

	// demonized: add user defined rotation to wallmark
	void AddStaticWallmark(CDB::TRI* pTri, const Fvector* pVerts, const Fvector& contact_point, ref_shader hTexture, float sz, float ttl, bool ignore_opt, float rotation);

	void AddSkeletonWallmark(intrusive_ptr<CSkeletonWallmark> wm);
	void AddSkeletonWallmark(const Fmatrix* xf, CKinematics* obj, ref_shader& sh, const Fvector& start,
	                         const Fvector& dir, float size, float ttl = 0.f, bool ignore_opt = false);

    void RemoveSkeletonWallmarksFromObject(CKinematics* obj);

    void UpdateWallmarks();

	// render
#if RENDER == R_R4
	// Render thread, once the visible objects are known: a worker culls and writes the marks for Render()
	void StartGather();
	void FinishGather();
	// Any thread: the marks of this frame are written when this returns
	void FinishParts();
#endif
	void Render();

	void clear();
};
