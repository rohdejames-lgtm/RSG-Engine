// xrCDB.cpp : Defines the entry point for the DLL application.
//

#include "stdafx.h"
#pragma hdrstop

#include "rsg_junction.h"
#include "profiler.h"
#include "cdb_tree_cache.h"
#include "cdb_checked_alloc.h"
#include <cmath>
#include <io.h>

#ifdef USE_ARENA_ALLOCATOR
static const u32	s_arena_size = (128+16)*1024*1024;
static char			s_fake_array[s_arena_size];
//doug_lea_allocator	g_collision_allocator( s_fake_array, s_arena_size, "collision" );
#endif // #ifdef USE_ARENA_ALLOCATOR

namespace Opcode
{
#	include "OPC_TreeBuilders.h"
} // namespace Opcode

using namespace CDB;
using namespace Opcode;

#include "rsg_junction.inl"
#include "world_pager.inl"

//BOOL APIENTRY DllMain( HANDLE hModule, 
BOOL DllMainIgnore1(HANDLE hModule,
                    u32 ul_reason_for_call,
                    LPVOID lpReserved
)
{
	switch (ul_reason_for_call)
	{
	case DLL_PROCESS_ATTACH:
	case DLL_THREAD_ATTACH:
	case DLL_THREAD_DETACH:
	case DLL_PROCESS_DETACH:
		break;
	}
	return TRUE;
}

// Model building
MODEL::MODEL()
#ifdef PROFILE_CRITICAL_SECTIONS
	:cs(MUTEX_PROFILE_ID(MODEL))
#endif // PROFILE_CRITICAL_SECTIONS
{
	tree = 0;
	tris = 0;
	tris_count = 0;
	verts = 0;
	verts_count = 0;
	status = S_INIT;
}

MODEL::~MODEL()
{
	syncronize(); // maybe model still in building
	async_cform_load.wait(); // a ready model's task may still be writing the tree cache
	status = S_INIT;
	xr_delete(junction);
	xr_delete(world);
	CDELETE(tree);
	CFREE(tris);
	tris_count = 0;
	CFREE(verts);
	verts_count = 0;
}

void MODEL::build(Fvector* V, int Vcnt, TRI* T, int Tcnt, build_callback* bc, void* bcp)
{
	build_internal(V, Vcnt, T, Tcnt, bc, bcp);
}

void MODEL::build_internal(Fvector* V, int Vcnt, TRI* T, int Tcnt, build_callback* bc, void* bcp)
{
	build_arrays(V, Vcnt, T, Tcnt, bc, bcp);
	build_tree();
}

void MODEL::build_arrays(Fvector* V, int Vcnt, TRI* T, int Tcnt, build_callback* bc, void* bcp)
{
	PROF_EVENT(PROF_CAT(Physics));

	R_ASSERT(S_INIT == status);
	R_ASSERT((Vcnt>=4)&&(Tcnt>=2));

	// verts
	status = S_BUILD;
	verts_count = Vcnt;
	verts = CALLOC_RAW(Fvector, verts_count);
	CopyMemory(verts, V, verts_count*sizeof(Fvector));

	// tris
	tris_count = Tcnt;
	tris = CALLOC_RAW(TRI, tris_count);
	CopyMemory(tris, T, tris_count*sizeof(TRI));

	// callback
	if (bc) bc(verts, Vcnt, tris, Tcnt, bcp);
}

bool MODEL::build_preview_arrays(const Fvector* V, u32 Vcnt, const TRI* T, u32 Tcnt,
	u32 added_vertices, u32 added_faces, append_preview* append, build_callback* remap, void* params)
{
	// The native tree uses signed counts, and its temporary index count is three per face.
	constexpr u32 max_count = 0x7fffffff;
	constexpr u32 max_faces = max_count / 3;
	if (status != S_INIT || !V || !T || !append || !remap || Vcnt < 4 || Tcnt < 2 ||
		!added_vertices || !added_faces || Vcnt > max_count || Tcnt > max_faces ||
		added_vertices > max_count - Vcnt || added_faces > max_faces - Tcnt)
		return false;
	const u32 final_vertices = Vcnt + added_vertices;
	const u32 final_faces = Tcnt + added_faces;
	if (final_vertices > size_t(-1) / sizeof(Fvector) || final_faces > size_t(-1) / sizeof(TRI) ||
		final_faces > size_t(-1) / sizeof(u32) / 3)
		return false;

	verts = CALLOC_RAW(Fvector, final_vertices);
	if (!verts)
		return false;
	tris = CALLOC_RAW(TRI, final_faces);
	if (!tris)
	{
		CFREE(verts);
		verts = nullptr;
		return false;
	}
	verts_count = int(final_vertices);
	tris_count = int(final_faces);
	status = S_PREVIEW_BUILD;
	CopyMemory(verts, V, size_t(Vcnt) * sizeof(Fvector));
	CopyMemory(tris, T, size_t(Tcnt) * sizeof(TRI));
	append(verts + Vcnt, tris + Tcnt, params);
	remap(verts, verts_count, tris, tris_count, params);
	return true;
}

bool MODEL::preview_tree_ready() const
{
	return (status == S_READY || status == S_PREVIEW_READY) && tree && !junction && !world && !tree->HasLeafNodes() && !tree->IsQuantized() &&
		tree->GetNbNodes() == u32(tris_count) - 1;
}

bool MODEL::preview_build_failed() const
{
	return status == S_PREVIEW_FAILED;
}

void MODEL::fail_preview_build()
{
	CFREE(tris);
	tris_count = 0;
	CFREE(verts);
	verts_count = 0;
	status = S_PREVIEW_FAILED;
}

bool MODEL::take_ready_preview(MODEL& candidate)
{
	// Called by the loading owner before reaching any reader publication point.
	if (status != S_INIT || candidate.status != S_PREVIEW_READY || !candidate.preview_tree_ready())
		return false;
	candidate.async_cform_load.wait();
	tree = candidate.tree;
	tris = candidate.tris;
	tris_count = candidate.tris_count;
	verts = candidate.verts;
	verts_count = candidate.verts_count;
	candidate.tree = nullptr;
	candidate.tris = nullptr;
	candidate.tris_count = 0;
	candidate.verts = nullptr;
	candidate.verts_count = 0;
	candidate.status = S_INIT;
	status = S_READY;
	return true;
}

static bool valid_preview_geometry(const Fvector* vertices, int vertex_count, const TRI* faces, int face_count)
{
	// Keep coordinate magnitudes well within the range used by float split statistics and AABBs.
	constexpr float max_coordinate = 1.e12f;
	const auto valid_coordinate = [max_coordinate](float value)
	{
		return std::isfinite(value) && std::fabs(value) <= max_coordinate;
	};
	for (int i = 0; i < vertex_count; ++i)
	{
		const Fvector& vertex = vertices[i];
		if (!valid_coordinate(vertex.x) || !valid_coordinate(vertex.y) || !valid_coordinate(vertex.z))
			return false;
	}
	for (int i = 0; i < face_count; ++i)
	{
		for (u32 index : faces[i].verts)
			if (index >= u32(vertex_count))
				return false;
	}
	return true;
}

void MODEL::build_tree()
{
	PROF_EVENT(PROF_CAT(Physics));

	const bool checked = status == S_PREVIEW_BUILD;
	if (status == S_PREVIEW_FAILED || status == S_PREVIEW_READY)
		return;
	if (checked && !valid_preview_geometry(verts, verts_count, tris, tris_count))
	{
		fail_preview_build();
		return;
	}
	// Allocate temporary "OPCODE" tris + convert tris to 'pointer' form
	u32* temp_tris = CALLOC_RAW(u32, tris_count*3);
	if (0 == temp_tris)
	{
		if (checked)
			fail_preview_build();
		return;
	}
	u32* temp_ptr = temp_tris;
	for (int i = 0; i < tris_count; i++)
	{
		*temp_ptr++ = tris[i].verts[0];
		*temp_ptr++ = tris[i].verts[1];
		*temp_ptr++ = tris[i].verts[2];
	}

	// Build a non quantized no-leaf tree
	OPCODECREATE OPCC;
	OPCC.NbTris = tris_count;
	OPCC.NbVerts = verts_count;
	OPCC.Tris = (unsigned*)temp_tris;
	OPCC.Verts = (Point*)verts;
	OPCC.Rules = SPLIT_COMPLETE | SPLIT_SPLATTERPOINTS | SPLIT_GEOMCENTER;
	OPCC.NoLeaf = true;
	OPCC.Quantized = false;
	// if (Memory.debug_mode) OPCC.KeepOriginal = true;

	if (checked)
	{
		OPCODE_Model* candidate = cdb_create_checked<OPCODE_Model>();
		const bool built = candidate && candidate->BuildChecked(OPCC);
		CFREE(temp_tris);
		if (!built)
		{
			CDELETE(candidate);
			fail_preview_build();
			return;
		}
		tree = candidate;
		status = S_PREVIEW_READY;
		return;
	}

	tree = CNEW(OPCODE_Model)();
	if (!tree->Build(OPCC))
	{
		// Do not free verts/tris here. build_arrays already handed them out and
		// callers may hold pointers into them. status stays S_BUILD, so the query
		// paths still refuse to use the tree.
		CFREE(temp_tris);
		return;
	};

	// Free temporary tris
	CFREE(temp_tris);

	status = S_READY;
}

// Collision tree cache on disk. Idea from OpenXRay xrCDB.cpp (PR #1881) and IX-Ray
// Collision/xrCDB.cpp; file layout and checks in cdb_tree_cache.h.

static u32 tree_cache_crc(const void* data, size_t bytes, u32 start)
{
	// in parts: the length argument is 32 bit, and the arrays of a large level may have more than 4 GB.
	// Up to 3.75 GB this is the one call it always was, so the caches of existing levels stay valid.
	const u8* part = (const u8*)data;
	u32 crc = start;
	do
	{
		const size_t count = (bytes > size_t(0xf0000000)) ? size_t(0xf0000000) : bytes;
		crc = crc32(part, u32(count), crc);
		part += count;
		bytes -= count;
	}
	while (bytes);
	return crc;
}

// Checksum of everything build_tree() reads
static u32 tree_source_crc(const Fvector* verts, int verts_count, const TRI* tris, int tris_count)
{
	u32 crc = tree_cache_crc(verts, size_t(verts_count) * sizeof(Fvector), 0);
	return tree_cache_crc(tris, size_t(tris_count) * sizeof(TRI), crc);
}

bool MODEL::load_tree(LPCSTR cache_file, u32 source_crc)
{
	FILE* file = fopen(cache_file, "rb");
	if (!file)
		return false;

	// A complete tree without leaf nodes has one node less than triangles
	const u32 nodes_count = u32(tris_count) - 1;
	const cdb_tree_cache::header expected = cdb_tree_cache::make_header<AABBNoLeafNode>(
		u32(verts_count), u32(tris_count), source_crc, nodes_count);

	cdb_tree_cache::header H;
	AABBNoLeafNode* nodes = 0;
	bool result = cdb_tree_cache::read_header(file, expected, H);
	if (result)
	{
		nodes = CALLOC(AABBNoLeafNode, nodes_count);
		result = nodes && cdb_tree_cache::read_nodes(file, H, nodes, &tree_cache_crc);
	}
	fclose(file);

	OPCODE_Model* loaded = result ? CNEW(OPCODE_Model)() : 0;
	if (!loaded || !loaded->Adopt(nodes, nodes_count))
	{
		CDELETE(loaded);
		CFREE(nodes);
		return false;
	}

	tree = loaded;
	status = S_READY;
	return true;
}

void MODEL::save_tree(LPCSTR cache_file, u32 source_crc) const
{
	if (tree->HasLeafNodes() || tree->IsQuantized() || (tree->GetNbNodes() != u32(tris_count) - 1))
		return;

	// Written beside the cache and renamed when it is complete and on the disk, so a half-written file is never read.
	// Two games at once write two files
	string_path temp_file;
	if (xr_strlen(cache_file) + 14 > sizeof(temp_file))
		return;
	xr_sprintf(temp_file, "%s.%08x.tmp", cache_file, u32(GetCurrentProcessId()));

	FILE* file = fopen(temp_file, "wb");
	if (!file)
		return;

	const cdb_tree_cache::header H = cdb_tree_cache::make_header<AABBNoLeafNode>(
		u32(verts_count), u32(tris_count), source_crc, tree->GetNbNodes());
	const AABBNoLeafNode* nodes = ((const AABBNoLeafTree*)tree->GetTree())->GetNodes();
	bool result = cdb_tree_cache::write(file, H, nodes, &tree_cache_crc) && !fflush(file) && !_commit(_fileno(file));
	if (fclose(file))
		result = false;

	if (!result || !MoveFileExA(temp_file, cache_file, MOVEFILE_REPLACE_EXISTING))
	{
		DeleteFileA(temp_file);
		Msg("! xrCDB: cannot write collision tree cache [%s]", cache_file);
	}
}

void MODEL::build_tree_cached(LPCSTR cache_file)
{
	// The stock cache checks links individually. Checked previews require a freshly built tree.
	if (status == S_PREVIEW_BUILD)
	{
		build_tree();
		return;
	}
	if (status == S_PREVIEW_FAILED || status == S_PREVIEW_READY)
		return;
	const u32 source_crc = tree_source_crc(verts, verts_count, tris, tris_count);
	if (load_tree(cache_file, source_crc))
	{
		Msg("* xrCDB: collision tree read from cache [%s]", cache_file);
		return;
	}

	build_tree();
	if (S_READY == status)
		save_tree(cache_file, source_crc);
}

u32 MODEL::memory()
{
	if (status == S_BUILD || status == S_PREVIEW_BUILD || status == S_PREVIEW_FAILED)
	{
		Msg("! xrCDB: model still isn't ready");
		return 0;
	}
	u32 V = verts_count * sizeof(Fvector);
	u32 T = tris_count * sizeof(TRI);
	if (world)
		return V + T + sizeof(*this) + sizeof(*world);
	if (junction)
	{
		const auto active = junction_snapshot();
		u32 bytes = V + T + sizeof(*this) + sizeof(*junction) + sizeof(*active);
		for (const auto& tile : active->tiles)
			if (tile) bytes += tile->GetUsedBytes() + sizeof(*tile);
		return bytes;
	}
	return tree->GetUsedBytes() + V + T + sizeof(*this) + sizeof(*tree);
}

// This is the constructor of a class that has been exported.
// see xrCDB.h for the class definition
COLLIDER::COLLIDER()
{
	ray_mode = 0;
	box_mode = 0;
	frustum_mode = 0;
	obb_mode = 0;
}

COLLIDER::~COLLIDER()
{
	r_free();
}

RESULT& COLLIDER::r_add()
{
	rd.push_back(RESULT());
	return rd.back();
}

void COLLIDER::r_free()
{
	rd.clear_and_free();
}
