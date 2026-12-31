#include "stdafx.h"

#include "xr_area.h"
#include "rsg_junction.h"
#include "../xrengine/xr_object.h"
#include "../xrengine/xrLevel.h"
#include "../xrengine/xr_collide_form.h"
#include "../xrCore/load_times.h"

#include <cstdlib>

using namespace collide;

//----------------------------------------------------------------------
// Class	: CObjectSpace
// Purpose	: stores space slots
//----------------------------------------------------------------------
CObjectSpace::CObjectSpace()
#ifdef DEBUG
	,m_pRender(0)
#endif
{
#ifdef DEBUG
	if( RenderFactory )	
		m_pRender = CNEW(FactoryPtr<IObjectSpaceRender>)() ;

	//sh_debug.create				("debug\\wireframe","$null");
#endif
	m_BoundingVolume.invalidate();
}

//----------------------------------------------------------------------
CObjectSpace::~CObjectSpace()
{
	//moved to ~IGameLevel
	//	Sound->set_geometry_occ		(NULL);
	//	Sound->set_handler			(NULL);
	//
#ifdef DEBUG
	//sh_debug.destroy			();
	CDELETE(m_pRender);
#endif
}

//----------------------------------------------------------------------

//----------------------------------------------------------------------
int CObjectSpace::GetNearest(xr_vector<ISpatialShared>& q_spatial, xr_vector<CObject*>& q_nearest, const Fvector& point, float range, CObject* ignore_object)
{
	q_spatial.clear_not_free();
	// Query objects
	q_nearest.clear_not_free();
	Fsphere Q;
	Q.set(point, range);
	Fvector B;
	B.set(range, range, range);
	g_SpatialSpace->q_box(q_spatial, 0, STYPE_COLLIDEABLE, point, B);

	// Iterate
	auto it = q_spatial.begin();
	auto end = q_spatial.end();
	for (; it != end; it++)
	{
		CObject* O = (*it)->dcast_CObject();
		if (0 == O)
			continue;

		if (O == ignore_object)
			continue;

		Fsphere mS = { O->SpatialComponent->spatial.sphere.P, O->SpatialComponent->spatial.sphere.R };
		if (Q.intersect(mS))
			q_nearest.push_back(O);
	}

	return (int)q_nearest.size();
}

//----------------------------------------------------------------------
int CObjectSpace::GetNearest(xr_vector<CObject*>& q_nearest, ICollisionForm* obj, float range)
{
	CObject* O = obj->Owner();
	return GetNearest(q_nearest, O->SpatialComponent->spatial.sphere.P, range + O->SpatialComponent->spatial.sphere.R, O);
}

//----------------------------------------------------------------------


// Name of the folder a file is in: "...\\levels\\l01_escape\\level.cform" gives "l01_escape"
static bool folder_name(LPCSTR file, string_path& name)
{
	int begin = -1, end = -1; // the last two separators
	for (int i = 0; file[i]; ++i)
	{
		if ((file[i] != '\\') && (file[i] != '/'))
			continue;
		begin = end;
		end = i;
	}

	if ((begin < 0) || (end - begin < 2))
		return false;

	const int length = end - begin - 1;
	CopyMemory(name, file + begin + 1, length);
	name[length] = 0;
	return true;
}

// This fixed fixture has six 16 m cells. Refuse malformed ranges before touching the
// game material table or starting collision jobs. Deck corners also check winding.
static bool valid_junction(const CDB::JunctionLayout& layout, const hdrCFORM& H,
	const Fvector* verts, const CDB::TRI* faces)
{
	// RSGJCD02: real terrain tiles, every face inside its own tile and no flat test deck.
	const bool terrain = memcmp(layout.magic, "RSGJCD02", 8) == 0;
	if (terrain)
	{
		const Fbox& b = H.aabb;
		if (!_finite(b.x1) || !_finite(b.x2) || !_finite(b.z1) || !_finite(b.z2) || !_finite(b.y1) ||
			b.x1 < -4096.f || b.x2 > 4096.f || b.z1 < -4096.f || b.z2 > 4096.f || b.y1 < -512.f || b.y1 > 24.f || b.y2 != 64.f ||
			!(layout.spawn_x > b.x1 && layout.spawn_x < b.x2 && layout.spawn_z > b.z1 && layout.spawn_z < b.z2))
			return false;
		for (u32 v = 0; v < H.vertcount; ++v)
			if (!_finite(verts[v].x) || !_finite(verts[v].y) || !_finite(verts[v].z) || verts[v].y < b.y1 || verts[v].y > 31.851f)
				return false;
		u32 first = 0;
		for (u32 i = 0; i < layout.count; ++i)
		{
			const auto& tile = layout.tiles[i];
			if (tile.x < -256 || tile.x > 255 || tile.z < -256 || tile.z > 255 || tile.first != first ||
				tile.count < 3 || tile.count > 512 || first + tile.count > H.facecount)
				return false;
			for (u32 j = first; j < first + tile.count; ++j)
			{
				if (faces[j].sector != 0) return false;
				for (u32 k = 0; k < 3; ++k)
					if (faces[j].verts[k] >= H.vertcount || tile.distance_sq(verts[faces[j].verts[k]].x, verts[faces[j].verts[k]].z) > 0.000001f)
						return false;
			}
			first += tile.count;
		}
		return first == H.facecount;
	}
	if (memcmp(layout.magic, "RSGJCD01", 8) != 0 || layout.spawn_x != -24.f || layout.spawn_z != -8.f)
		return false;
	const Fbox& box = H.aabb;
	if (box.x1 != -40.f || box.x2 != 40.f || box.z1 != -24.f || box.z2 != 24.f ||
		!_finite(box.y1) || box.y1 < -512.f || box.y1 > 24.f || box.y2 != 64.f)
		return false;
	for (u32 v = 0; v < H.vertcount; ++v)
	{
		const auto& p = verts[v];
		if (!_finite(p.x) || !_finite(p.y) || !_finite(p.z) || p.y < box.y1 || p.y > 32.f)
			return false;
	}
	static const int cells[][2] = {{-2,-1}, {-1,-1}, {0,-1}, {1,-1}, {-1,0}, {0,0}};
	static const int corners[][2] = {{0,0}, {0,16}, {16,16}, {0,0}, {16,16}, {16,0}};
	u32 first = 0;
	for (u32 i = 0; i < CDB::junction_tiles; ++i)
	{
		const auto& tile = layout.tiles[i];
		if (tile.x != cells[i][0] || tile.z != cells[i][1] || tile.first != first ||
			tile.count < 3 || tile.count > 512 || first + tile.count > H.facecount)
			return false;
		const u32 end = first + tile.count;
		for (u32 j = first; j < end; ++j)
		{
			if (faces[j].sector != 0) return false;
			for (u32 k = 0; k < 3; ++k)
			{
				if (faces[j].verts[k] >= H.vertcount) return false;
				const auto& p = verts[faces[j].verts[k]];
				if (j < end - 2)
				{
					if (p.y > 31.851f || tile.distance_sq(p.x, p.z) > 0.000001f)
						return false;
				}
				else
				{
					const auto& c = corners[(j - (end - 2)) * 3 + k];
					if (p.x != tile.x * 16 + c[0] || p.y != 32.f || p.z != tile.z * 16 + c[1])
						return false;
				}
			}
		}
		first = end;
	}
	return first == H.facecount;
}

namespace
{
[[noreturn]] void abort_wall_intact_publication(const char* message) noexcept
{
	OutputDebugStringA(message);
	TerminateProcess(GetCurrentProcess(), 3);
	std::abort();
}
}

void CObjectSpace::AdoptReadyWallIntactPreview(CDB::MODEL& candidate, Fbox bounds) noexcept
{
	// The isolated level writer calls this once for a fresh ObjectSpace while
	// all readers and previous-level work are quiescent.
	if (!g_SpatialSpace || !g_SpatialSpacePhysic || !g_SpatialSpaceLights ||
		Static.get_verts() || Static.get_tris() || Static.is_junction() || !candidate.preview_tree_ready())
		abort_wall_intact_publication("[RSG-WM14-WALL-INTACT] invalid publication state\n");

	try
	{
        if (!g_SpatialSpace->initialize_wall_intact_preview(bounds) ||
            !g_SpatialSpacePhysic->initialize_wall_intact_preview(bounds) ||
            !g_SpatialSpaceLights->initialize_wall_intact_preview(bounds))
            abort_wall_intact_publication("[WM14-WALL-INTACT] invalid spatial bounds\n");
		m_BoundingVolume.set(bounds);

		// Commit the model only after its spatial bounds are installed. The
		// checked transfer requires S_INIT and moves the existing allocation.
        const Fvector* const vertices = candidate.get_verts();
        const CDB::TRI* const triangles = candidate.get_tris();
		if (!Static.take_ready_preview(candidate) ||
            Static.get_verts() != vertices || Static.get_tris() != triangles)
			abort_wall_intact_publication("[RSG-WM14-WALL-INTACT] model transfer failed\n");
	}
	catch (...)
	{
		// The process-wide spatial writer has no rollback after a failed resize.
		abort_wall_intact_publication("[RSG-WM14-WALL-INTACT] spatial publication failed\n");
	}
}

void CObjectSpace::Load(CDB::build_callback build_callback)
{
	string_path world_file;
	if (FS.exist(world_file, "$level$", "level.rsgworld"))
	{
		// The level's own collision only tells the sector of its ground
		u16 sector = 0;
		if (IReader* file = FS.r_open("$level$", "level.cform"))
		{
			hdrCFORM H;
			const size_t length = file->length();
			if (length >= sizeof(H))
			{
				file->r(&H, sizeof(H));
				if (H.facecount && length >= sizeof(H) + size_t(H.vertcount) * sizeof(Fvector) + sizeof(CDB::TRI))
					sector = reinterpret_cast<const CDB::TRI*>(static_cast<const Fvector*>(file->pointer()) + H.vertcount)->sector;
			}
			FS.r_close(file);
		}
		if (Static.open_world(world_file, sector, m_BoundingVolume))
		{
			g_SpatialSpace->initialize(m_BoundingVolume);
			g_SpatialSpacePhysic->initialize(m_BoundingVolume);
			g_SpatialSpaceLights->initialize(m_BoundingVolume);
			CInifile ini(world_file, TRUE, TRUE, FALSE);
			Fvector2 spawn{0.f, 0.f};
			if (ini.line_exist("world", "spawn"))
				spawn = ini.r_fvector2("world", "spawn");
			Static.update_world(Fvector().set(spawn.x, 0.f, spawn.y), 0, true);
			return;
		}
	}
	if (Core.ParamsData.test(ECoreParams::rsg_outlands_junction))
	{
		string_path level_file, level_name;
		FS.update_path(level_file, "$level$", "level.cform");
		if (folder_name(level_file, level_name) && _stricmp(level_name, "rsg_outlands_junction") == 0)
		{
			auto owned = std::make_unique<CDB::JunctionLayout>();
			CDB::JunctionLayout& layout = *owned;
			auto* index = FS.r_open("$level$", "level.rsgcdb");
			CHECK_OR_EXIT(index && index->length() >= CDB::junction_header_bytes + sizeof(CDB::JunctionTile), "Missing or truncated junction index");
			index->r(&layout, CDB::junction_header_bytes);
			const size_t tile_bytes = index->length() - CDB::junction_header_bytes;
			layout.count = u32(tile_bytes / sizeof(CDB::JunctionTile));
			CHECK_OR_EXIT(tile_bytes % sizeof(CDB::JunctionTile) == 0 && layout.count <= CDB::junction_max_tiles &&
				(layout.terrain() || layout.count == CDB::junction_tiles), "Bad junction tile count");
			index->r(layout.tiles, int(tile_bytes));
			FS.r_close(index);

			hdrCFORM H;
			auto* file = FS.r_open("$level$", "level.cform");
			CHECK_OR_EXIT(file && file->length() >= sizeof(H), "Missing junction CFORM");
			file->r(&H, sizeof(H));
			CHECK_OR_EXIT(H.version == CFORM_CURRENT_VERSION && H.vertcount >= 4 && H.vertcount <= (layout.terrain() ? CDB::junction_max_tiles * 81 : 4096) &&
				H.facecount <= layout.count * 512 &&
				file->length() == sizeof(H) + H.vertcount * sizeof(Fvector) + H.facecount * sizeof(CDB::TRI),
				"Invalid junction CFORM header");
			auto* verts = static_cast<Fvector*>(file->pointer());
			auto* faces = reinterpret_cast<CDB::TRI*>(verts + H.vertcount);
			CHECK_OR_EXIT(valid_junction(layout, H, verts, faces), "Invalid junction tile ranges or geometry");

			m_BoundingVolume.set(H.aabb);
			g_SpatialSpace->initialize(m_BoundingVolume);
			g_SpatialSpacePhysic->initialize(m_BoundingVolume);
			g_SpatialSpaceLights->initialize(m_BoundingVolume);
			Static.build_arrays(verts, H.vertcount, faces, H.facecount, build_callback);
			FS.r_close(file);
			Static.build_junction(layout);
			return;
		}
	}
	Load("$level$", "level.cform", build_callback);
}

void CObjectSpace::Load(LPCSTR path, LPCSTR fname, CDB::build_callback build_callback)
{
#ifdef USE_ARENA_ALLOCATOR
	Msg( "CObjectSpace::Load, g_collision_allocator.get_allocated_size() - %d", int(g_collision_allocator.get_allocated_size()/1024.0/1024) );
#endif // #ifdef USE_ARENA_ALLOCATOR
	IReader* F = FS.r_open(path, fname);
	R_ASSERT(F);

	// -cdb_cache: keep each level's collision tree in appdata\\cdb_cache between runs.
	// Idea from OpenXRay (PR #1881) and IX-Ray. Without the option nothing changes.
	string_path tree_cache = "";
	if (strstr(Core.Params, "-cdb_cache") && FS.path_exist("$app_data_root$"))
	{
		string_path level_file, level_name, cache_name;
		FS.update_path(level_file, path, fname);
		if (folder_name(level_file, level_name))
		{
			strconcat(sizeof(cache_name), cache_name, "cdb_cache\\", level_name, ".tree");
			FS.update_path(tree_cache, "$app_data_root$", cache_name);
			VerifyPath(tree_cache);
		}
	}

	Load(F, build_callback, tree_cache[0] ? tree_cache : 0);
}

void CObjectSpace::Load(IReader* F, CDB::build_callback build_callback, LPCSTR tree_cache)
{
	hdrCFORM H;
	F->r(&H, sizeof(hdrCFORM));
	R_ASSERT(CFORM_CURRENT_VERSION == H.version);
	m_BoundingVolume.set(H.aabb);

	g_SpatialSpace->initialize(m_BoundingVolume);
	g_SpatialSpacePhysic->initialize(m_BoundingVolume);
	g_SpatialSpaceLights->initialize(m_BoundingVolume);

	// Copy the geometry out of the reader on this thread, so GetStaticVerts() and
	// GetStaticTris() return usable arrays before Load returns. The reader can then
	// be closed here instead of from the task.
	Fvector* verts = (Fvector*)F->pointer();
	CDB::TRI* tris = (CDB::TRI*)(verts + H.vertcount);
	Static.build_arrays(verts, H.vertcount, tris, H.facecount, build_callback);
	FS.r_close(F);

	// Only the OPCODE tree build goes to the background. It is the expensive half,
	// so the overlap with the rest of the level load is kept. The four syncronize()
	// calls in the CDB query paths already cover the tree.
	const DWORD this_thread_id = GetCurrentThreadId();
	const xr_string cache_file = tree_cache ? tree_cache : "";
	Static.async_cform_load.run([this, this_thread_id, cache_file]()
	{
		if (this_thread_id != GetCurrentThreadId()) { PROF_THREAD("X-Ray PPL Thread") }
		PROF_EVENT("Async cform tree build", PROF_CAT(Scene));
		load_times::step time("collision tree");
		if (cache_file.empty())
			Static.build_tree();
		else
			Static.build_tree_cached(cache_file.c_str()); // checksum, file read and write all stay on this task
	});
}

void CObjectSpace::Create(Fvector* verts, CDB::TRI* tris, const hdrCFORM& H, CDB::build_callback build_callback, bool init_bounds)
{
	Static.build(verts, H.vertcount, tris, H.facecount, build_callback);

	if (init_bounds)
	{
		m_BoundingVolume.set(H.aabb);

		g_SpatialSpace->initialize(m_BoundingVolume);
		g_SpatialSpacePhysic->initialize(m_BoundingVolume);
		g_SpatialSpaceLights->initialize(m_BoundingVolume);
	}
}

//----------------------------------------------------------------------
#ifdef DEBUG
void CObjectSpace::dbgRender()
{
	(*m_pRender)->dbgRender();
}
/*
void CObjectSpace::dbgRender()
{
	R_ASSERT(bDebug);

	RCache.set_Shader(sh_debug);
	for (u32 i=0; i<q_debug.boxes.size(); i++)
	{
		Fobb&		obb		= q_debug.boxes[i];
		Fmatrix		X,S,R;
		obb.xform_get(X);
		RCache.dbg_DrawOBB(X,obb.m_halfsize,D3DCOLOR_XRGB(255,0,0));
		S.scale		(obb.m_halfsize);
		R.mul		(X,S);
		RCache.dbg_DrawEllipse(R,D3DCOLOR_XRGB(0,0,255));
	}
	q_debug.boxes.clear();

	for (i=0; i<dbg_S.size(); i++)
	{
		std::pair<Fsphere,u32>& P = dbg_S[i];
		Fsphere&	S = P.first;
		Fmatrix		M;
		M.scale		(S.R,S.R,S.R);
		M.translate_over(S.P);
		RCache.dbg_DrawEllipse(M,P.second);
	}
	dbg_S.clear();
}
*/
#endif
