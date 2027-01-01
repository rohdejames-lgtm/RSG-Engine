#ifndef XRCDB_H
#define XRCDB_H

//#pragma once
#include <bitset>
// The following ifdef block is the standard way of creating macros which make exporting
// from a DLL simpler. All files within this DLL are compiled with the XRCDB_EXPORTS
// symbol defined on the command line. this symbol should not be defined on any project
// that uses this DLL. This way any other project whose source files include this file see
// XRCDB_API functions as being imported from a DLL, wheras this DLL sees symbols
// defined with this macro as being exported.
#ifdef XRCDB_EXPORTS
#define XRCDB_API
//__declspec(dllexport)
#else
#define XRCDB_API
//__declspec(dllimport)
#endif
#ifdef M_VISUAL
#define ALIGN(a) __declspec(align(a))
#else
#define ALIGN(a)
#endif

#include "../xrCore/profiler.h"
#include "../xrCore/load_times.h"
#include "vertex_grid.h"

// forward declarations
class CFrustum;

namespace Opcode
{
	class OPCODE_Model;
	class AABBNoLeafNode;
};

#pragma pack(push,8)
namespace CDB
{
	// Triangle
	class XRCDB_API TRI //*** 16 bytes total (was 32 :)
	{
	public:
		u32 verts [3]; // 3*4 = 12b
		union
		{
			u32 dummy; // 4b
			struct
			{
				u32 material:14; // 
				u32 suppress_shadows:1; // 
				u32 suppress_wm:1; // 
				u32 sector:16; // 
			};
		};

	public:
		IC u32 IDvert(u32 ID) { return verts[ID]; }
	};

	// One triangle by value, from MODEL::resolve: stays readable when its page is gone. verts only tell whether two
	// triangles share a corner, the positions are in v. None (the page is gone): id -1, material 0, flat, facing up
	struct StaticTri : TRI
	{
		Fvector v[3];
		int id;

		StaticTri() : id(-1)
		{
			verts[0] = verts[1] = verts[2] = 0;
			dummy = 0;
			v[0].set(0.f, 0.f, 0.f);
			v[1].set(0.f, 0.f, 1.f);
			v[2].set(1.f, 0.f, 0.f);
		}
		bool found() const { return id >= 0; }
		Fvector normal() const { return Fvector().mknormal(v[0], v[1], v[2]); }
	};

	// Build callback
	typedef void __stdcall build_callback(Fvector* V, int Vcnt, TRI* T, int Tcnt, void* params);

	// Model definition
	constexpr u32 junction_max_tiles = 32768;
	using JunctionMask = std::bitset<junction_max_tiles>;
	struct JunctionLayout;
	struct JunctionState;
	struct JunctionTrees;
	// Name of a game material -> the low 16 bits of TRI::dummy. Returns false for an unknown name. Set by the game.
	using WorldMaterial = bool(LPCSTR name, u16& bits);
	extern WorldMaterial* world_material;
	// Numbers of triangles: 23 bits for the place in the arrays, above them 8 bits of generation, 1..254; 255: the coarse world.
	// The first quarter of the places belongs to the ground (256 pages), the rest to the objects (world_objects.inl)
	constexpr u32 world_tris_max = 1u << 23, world_ground_tris = world_tris_max / 4, world_coarse_generation = 255;
	extern float world_object_reach; // r4_world_objects: an object is drawn up to so many times its radius away. 0: none
	struct WorldPager;
	struct WorldRoots;
	struct WorldGrass;
	struct WorldDrawSet;
	class COLLIDER;
	class XRCDB_API MODEL
	{
		friend class COLLIDER;

		enum
		{
			S_READY = 0,
			S_INIT = 1,
			S_BUILD = 2,
			S_PREVIEW_BUILD = 3,
			S_PREVIEW_FAILED = 4,
			S_PREVIEW_READY = 5,
			S_forcedword = u32(-1)
		};

	private:
		Opcode::OPCODE_Model* tree;
		xr_atomic_u32 status;

		// tris
		TRI* tris;
		int tris_count;
		Fvector* verts;
		int verts_count;
		JunctionState* junction = nullptr;
		std::shared_ptr<const JunctionTrees> junction_snapshot() const;
		WorldPager* world = nullptr;
		std::shared_ptr<const WorldRoots> world_roots() const;
		template<class Visit> void visit_roots(COLLIDER& to, Visit visit) const;
		bool resolve_world(int id, StaticTri& to) const;
	public:
		// The triangle with a number that a query gave, now or long ago. Numbers of a paged world carry the generation
		// of their page: false and none when that page has been unloaded, even if its place holds another page now.
		// From any thread. The arrays below are for whoever knows that they are not those of a paged world
		bool resolve(int id, StaticTri& to) const
		{
			if (world)
				return resolve_world(id, to);
			if (u32(id) >= u32(tris_count))
			{
				to = StaticTri();
				return false;
			}
			static_cast<TRI&>(to) = tris[id];
			for (int i = 0; i < 3; ++i)
				to.v[i] = verts[to.verts[i]];
			to.id = id;
			return true;
		}
		// Number of the present set of pages, never 0. missing: the world has a page at x, z, but its ground is not loaded
		// Then top is a height that ground there does not reach above
		u32 world_ground(float x, float z, bool& missing, float& top) const;
		// The pages whose ground came after the set of pages `seen` (0: all), as boxes; seen becomes the present set. Only if is_world()
		void world_came(u32& seen, xr_vector<Fbox>& to) const;
		// Where objects need ground, near or far from the focus: all of them each time. The pages come with later updates
		void pin_world(const Fvector* at, u32 count);
		// For a load only, it waits: the ground at a place is there on return, and pinned. focus: where the player is. False: no place left
		bool ensure_world(const Fvector& focus, const Fvector& at, u32 frame);
		// The counts of a load start anew; one line with them. late: bodies made after the loading screen. held: how often a body met no ground
		void world_load_begins();
		void world_load_over(u32 late) const;
		// The end of a ray query: the coarse ground where no page is loaded. Only if is_world()
		void ray_beyond(COLLIDER& to, const Fvector& from, const Fvector& dir, float range, bool first, bool nearest) const;
		bool is_junction() const { return junction != nullptr; }
		// The paged world, world_pager.h
		bool is_world() const { return world != nullptr; }
		bool is_paged() const { return junction || world; } // no triangle may be remembered between queries
		bool open_world(LPCSTR path, u16 sector, Fbox& box);
		void update_world(const Fvector& focus, u32 frame, bool first = false); // ground at the focus is there on return
		std::shared_ptr<const WorldDrawSet> world_drawn() const;
		// The ground for grass of the pages with collision, sorted by x, z. False: the same as in the set number 'seen'
		bool world_grass(u32& seen, std::vector<std::shared_ptr<const WorldGrass>>& to) const;
		void build_junction(const JunctionLayout& layout);
		void update_junction(const Fvector& actor, u32 frame);
		void junction_residency(JunctionMask& out) const;
		bool junction_terrain() const;
		bool junction_geometry(u32 tile, const Fvector*& vertices, u32& vertex_count,
			const TRI*& faces, u32& face_count) const;
		MODEL();
		~MODEL();

		IC Fvector* get_verts() { return verts; }
		IC const Fvector* get_verts() const { return verts; }
		IC int get_verts_count() const { return verts_count; }
		IC const TRI* get_tris() const { return tris; }
		IC TRI* get_tris() { return tris; }
		IC int get_tris_count() const { return tris_count; }
		xr_task_group async_cform_load;
		IC void syncronize()
		{
			if (status != S_READY && status != S_PREVIEW_READY && status != S_PREVIEW_FAILED)
			{
				Log ("! WARNING: syncronized CDB::query");
				PROF_EVENT("CDB::MODEL::syncronize", PROF_CAT(Wait));
				load_times::step time("wait for a collision tree");
				async_cform_load.wait();
			}
		}

		static void build_thread(void*);
		// Copies the geometry and runs the material remap callback. This is the cheap
		// half, and it publishes verts/tris, so callers that only read the arrays
		// need nothing else.
		void build_arrays(Fvector* V, int Vcnt, TRI* T, int Tcnt, build_callback* bc = NULL, void* bcp = NULL);

		// Preview-only loader contract. The caller owns this unpublished model, validates the inputs
		// needed by the synchronous callbacks, and probes the checked tree before transfer.
		using append_preview = void(Fvector* vertex_tail, TRI* face_tail, void* params);
		bool build_preview_arrays(const Fvector* V, u32 Vcnt, const TRI* T, u32 Tcnt,
			u32 added_vertices, u32 added_faces, append_preview* append, build_callback* remap, void* params);
		bool preview_tree_ready() const;
		bool preview_build_failed() const;
		bool take_ready_preview(MODEL& candidate);

		// Builds the OPCODE tree over the arrays published by build_arrays. This is
		// the expensive half and the only part worth moving to a background task.
		void build_tree();
		// build_tree() with the tree kept in a file between runs (command line -cdb_cache).
		// The file is used only if it was written from the same vertices and triangles by
		// the same file version; anything else builds the tree as before and rewrites it.
		void build_tree_cached(LPCSTR cache_file);
		void build_internal(Fvector* V, int Vcnt, TRI* T, int Tcnt, build_callback* bc = NULL, void* bcp = NULL);
		void build(Fvector* V, int Vcnt, TRI* T, int Tcnt, build_callback* bc = NULL, void* bcp = NULL);
		u32 memory();

	private:
		void fail_preview_build();
		bool load_tree(LPCSTR cache_file, u32 source_crc);
		void save_tree(LPCSTR cache_file, u32 source_crc) const;
	};

	// Collider result
	struct XRCDB_API RESULT
	{
		Fvector verts [3];

		union
		{
			u32 dummy; // 4b
			struct
			{
				u32 material:14; // 
				u32 suppress_shadows:1; // 
				u32 suppress_wm:1; // 
				u32 sector:16; // 
			};
		};

		int id;
		float range;
		float u, v;
	};

	// Collider Options
	enum
	{
		OPT_CULL = (1 << 0),
		OPT_ONLYFIRST = (1 << 1),
		OPT_ONLYNEAREST = (1 << 2),
		OPT_FULL_TEST = (1 << 3) // for box & frustum queries - enable class III test(s)
	};

	// Whether a triangle lets nothing through
	typedef bool tri_opaque(const TRI& tri);

	// Collider itself
	class XRCDB_API COLLIDER
	{
		// Ray data and methods
		u32 ray_mode;
		u32 box_mode;
		u32 frustum_mode;
		u32 obb_mode;

		// Result management
		xr_vector<RESULT> rd;
	public:
		COLLIDER();
		~COLLIDER();

		ICF void ray_options(u32 f) { ray_mode = f; }
		void ray_query(const MODEL* m_def, const Fvector& r_start, const Fvector& r_dir, float r_range = 10000.f);
		// Like ray_query without OPT_ONLYFIRST and OPT_ONLYNEAREST, but it stops looking behind the nearest opaque
		// triangle: up to and including that one the hits are the same, of those behind it some may be missing.
		// For whoever stops at the first opaque hit anyway
		void ray_query_sight(const MODEL* m_def, const Fvector& r_start, const Fvector& r_dir, float r_range,
		                     tri_opaque* opaque);

		ICF void box_options(u32 f) { box_mode = f; }
		void box_query(const MODEL* m_def, const Fvector& b_center, const Fvector& b_dim);

		ICF void frustum_options(u32 f) { frustum_mode = f; }
		void frustum_query(const MODEL* m_def, const CFrustum& F);

		ICF void obb_options(u32 f) { obb_mode = f; }
		void obb_query(const MODEL* m_def, const Fobb& _obb);

		ICF RESULT* r_begin() { return &*rd.begin(); };
		ICF RESULT* r_end() { return &*rd.end(); };
		RESULT& r_add();
		void r_free();
		ICF int r_count() { return rd.size(); };
		ICF void r_clear() { rd.clear_not_free(); };
		ICF void r_clear_compact() { rd.clear_and_free(); };
		IC xr_vector<RESULT>& r_vec() { return rd; };
		// Puts the generation of a page on the numbers found in it: those after the first `before`, and the first,
		// which a search for the nearest writes over
		void r_tag(int before, u32 tag)
		{
			const auto mark = [tag](RESULT& r) { if (u32(r.id) < world_tris_max) r.id |= int(tag); };
			if (rd.empty())
				return;
			mark(rd.front());
			for (int i = before; i < int(rd.size()); ++i)
				mark(rd[i]);
		}
	};

	//
	class XRCDB_API Collector
	{
	public:
#pragma pack(push,1)
		struct edge
		{
			u32 face_id;
			u32 edge_id;
			u32 vertex_id0;
			u32 vertex_id1;
		};
#pragma pack(pop)

		xr_vector<Fvector> verts;
		xr_vector<TRI> faces;
		xr_vector<edge>		edges;

		u32 VPack(const Fvector& V, float eps);

		void add_face(const Fvector& v0, const Fvector& v1, const Fvector& v2, u16 material, u16 sector);
		void add_face_D(const Fvector& v0, const Fvector& v1, const Fvector& v2, u32 dummy);
		void add_face_packed(const Fvector& v0, const Fvector& v1, const Fvector& v2, u16 material, u16 sector,
		                     float eps = EPS);
		void add_face_packed_D(const Fvector& v0, const Fvector& v1, const Fvector& v2, u32 dummy, float eps = EPS);
		void remove_duplicate_T();
		void calc_adjacency(xr_vector<u32>& dest);

		Fvector* getV() { return &*verts.begin(); }
		size_t getVS() { return verts.size(); }
		TRI* getT() { return &*faces.begin(); }
		size_t getTS() { return faces.size(); }
		ICF void			reserve			(u32 tris_size){ faces.reserve(tris_size); verts.reserve(tris_size*3); }

		void clear()
		{
			verts.clear();
			faces.clear();
		}
	};

	// For many faces: finds shared vertices in a grid instead of by going through all of them. Same vertices, same faces
	class GridCollector : public Collector
	{
		vertex_grid<Fvector> grid;

		u32 pack(const Fvector& V)
		{
			const u32 found = grid.find(verts, V);
			if (found == verts.size())
			{
				verts.push_back(V);
				grid.added(verts);
			}
			return found;
		}

	public:
		explicit GridCollector(float eps) : grid(eps) {}

		void add_face_packed_D(const Fvector& v0, const Fvector& v1, const Fvector& v2, u32 dummy)
		{
			TRI T;
			T.verts[0] = pack(v0);
			T.verts[1] = pack(v1);
			T.verts[2] = pack(v2);
			T.dummy = dummy;
			faces.push_back(T);
		}
	};

	struct non_copyable
	{
		non_copyable()
		{
		}

	private:
		non_copyable(const non_copyable&)
		{
		}

		non_copyable& operator=(const non_copyable&)
		{
		}
	};

#pragma warning(push)
#pragma warning(disable:4275)
	const u32 clpMX = 24, clpMY = 16, clpMZ = 24;

	class XRCDB_API CollectorPacked : public non_copyable
	{
		typedef xr_vector<u32> DWORDList;
		typedef DWORDList::iterator DWORDIt;

	private:
		xr_vector<Fvector> verts;
		xr_vector<TRI> faces;
		xr_vector<u32> flags;
		Fvector VMmin, VMscale;
		DWORDList VM [clpMX + 1][clpMY + 1][clpMZ + 1];
		Fvector VMeps;

		u32 VPack(const Fvector& V);
	public:
		CollectorPacked(const Fbox& bb, int apx_vertices = 5000, int apx_faces = 5000);

		//		__declspec(noinline) CollectorPacked &operator=	(const CollectorPacked &object)
		//		{
		//			verts
		//		}

		void add_face(const Fvector& v0, const Fvector& v1, const Fvector& v2, u16 material, u16 sector, u32 flags);
		void add_face_D(const Fvector& v0, const Fvector& v1, const Fvector& v2, u32 dummy, u32 flags);

		xr_vector<Fvector>& getV_Vec() { return verts; }
		Fvector* getV() { return &*verts.begin(); }
		size_t getVS() { return verts.size(); }
		TRI* getT() { return &*faces.begin(); }
		u32 getfFlags(u32 index) { return flags[index]; }
		IC TRI& getT(u32 index) { return faces[index]; }
		size_t getTS() { return faces.size(); }
		void clear();
	};
#pragma warning(pop)
};

#pragma pack(pop)
#endif
