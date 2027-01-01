// DetailManager.h: interface for the CDetailManager class.
//
//////////////////////////////////////////////////////////////////////
#pragma once

#include "../../xrCore/xrpool.h"
#include "detailformat.h"
#include "detailmodel.h"
#include "light.h"
#include <memory>
#include <vector>
#ifdef USE_DX11
#include "DetailInstances.h"
#endif

namespace CDB { struct WorldGrass; }

class CDSGraphManager;
class CBackend;

#ifdef _EDITOR
//.	#include	"ESceneClassList.h"
	const int	dm_max_decompress	= 14;
	class CCustomObject;
	typedef u32	ObjClassID;

    typedef xr_list<CCustomObject*> 		ObjectList;
    typedef ObjectList::iterator 			ObjectIt;
    typedef xr_map<ObjClassID,ObjectList> 	ObjectMap;
    typedef ObjectMap::iterator 			ObjectPairIt;

#else
const int dm_max_decompress = 7;
#endif
//const int		dm_size				= 24;								//!
const int dm_cache1_count = 4; // 
//const int 		dm_cache1_line		= dm_size*2/dm_cache1_count;		//! dm_size*2 must be div dm_cache1_count
const int dm_max_objects = 16383; // v4 14-bit id range (0x3FFF reserved for empty)
const int dm_obj_in_slot = 4;
//const int		dm_cache_line		= dm_size+1+dm_size;
//const int		dm_cache_size		= dm_cache_line*dm_cache_line;
//const float		dm_fade				= float(2*dm_size)-.5f;
const float dm_slot_size = DETAIL_SLOT_SIZE;


//AVO: detail radius
#include "../../build_config_defines.h"
#ifdef DETAIL_RADIUS
const u32 dm_max_cache_size = 62001 * 2; // assuming max dm_size = 124
extern u32 dm_size;
extern u32 dm_cache1_line;
extern u32 dm_cache_line;
extern u32 dm_cache_size;
extern float dm_fade;
extern u32 dm_current_size; //				= iFloor((float)ps_r__detail_radius/4)*2;				//!
extern u32 dm_current_cache1_line;
//		= dm_current_size*2/dm_cache1_count;		//! dm_current_size*2 must be div dm_cache1_count
extern u32 dm_current_cache_line; //		= dm_current_size+1+dm_current_size;
extern u32 dm_current_cache_size; //		= dm_current_cache_line*dm_current_cache_line;
extern float dm_current_fade; //				= float(2*dm_current_size)-.5f;
extern float ps_current_detail_density;
extern float ps_current_detail_height;
#else
const int		dm_size = 24;								//!
const int 		dm_cache1_line = dm_size * 2 / dm_cache1_count;		//! dm_size*2 must be div dm_cache1_count
const int		dm_cache_line = dm_size + 1 + dm_size;
const int		dm_cache_size = dm_cache_line * dm_cache_line;
const float		dm_fade = float(2 * dm_size) - .5f;
#endif


class ECORE_API CDetailManager
{
public:

#ifndef USE_DX11
	float fade_distance = 99999;
	Fvector light_position;

	void details_clear();
#endif

	struct SlotItem
	{
		// один кустик
		Fvector hpb;
		Fvector pos;
		float c_hemi;
		float c_sun;
		Fvector normal;
#ifndef USE_DX11
		// DX11 keeps per-frame values in the slot's packed instances.
		float scale_calculated;
		float distance;
		Fvector position;
		float alpha;
		float alpha_target;
#endif
#if RENDER==R_R1
		Fvector c_rgb;
#endif

		float scale;
		u8 vis_ID; // индекс в visibility списке он же тип [не качается, качается1, качается2]
	};

	DEFINE_VECTOR(SlotItem*, SlotItemVec, SlotItemVecIt);

#ifndef USE_DX11
	class VisibleSlotList
	{
		xr_vector<const SlotItemVec*> m_slots;
		u32 m_total_items = 0;

	public:
		// Slot lists must be finalized before insertion and remain unchanged until clear.
		void add(const SlotItemVec& items)
		{
			if (items.empty())
				return;
			m_slots.push_back(&items);
			m_total_items += items.size();
		}

		void clear_not_free()
		{
			m_slots.clear_not_free();
			m_total_items = 0;
		}

		bool empty() const { return m_slots.empty(); }
		u32 total_items() const { return m_total_items; }
		auto begin() const { return m_slots.begin(); }
		auto end() const { return m_slots.end(); }
	};
#endif

	struct SlotPart
	{
		// 
		u32 id; // ID модельки
		SlotItemVec items; // список кустиков
#ifdef USE_DX11
		DetailSlotInstances packed[3]; // visible blades by variant, rebuilt when the slot is refreshed
		std::unique_ptr<DetailOldPart> old; // the same for models with an old shader
#else
		SlotItemVec r_items[3]; // список кустиков for render
#endif
	};

	enum SlotType
	{
		stReady = 0,
		// Ready to use
		stPending,
		// Pending for decompression

		stFORCEDWORD = 0xffffffff
	};

	struct Slot
	{
		// распакованый слот размером DETAIL_SLOT_SIZE
		struct
		{
			u32 empty :1;
			u32 type :1;
			u32 frame :30;
		};

		int sx, sz; // координаты слота X x Y
		vis_data vis; // 
		SlotPart G[dm_obj_in_slot]; // 
		bool hidden;

		Slot()
		{
			frame = 0;
			empty = 1;
			hidden = false;
			type = stReady;
			sx = sz = 0;
			vis.clear();
		}
	};

	struct CacheSlot1
	{
		u32 empty;
		vis_data vis;
		Slot** slots[dm_cache1_count * dm_cache1_count];

		CacheSlot1()
		{
			empty = 1;
			vis.clear();
		}
	};

#ifdef USE_DX11
	typedef xr_vector<DetailSlotRefs> vis_list;
#else
	typedef xr_vector<VisibleSlotList> vis_list;
#endif
	typedef xr_vector<CDetail*> DetailVec; // dynamic; 14-bit id range enforced at Load()
	typedef DetailVec::iterator DetailIt;
	typedef poolSS<SlotItem, 4096> PSS;
public:
	int dither [16][16];
public:
	// swing values
	struct SSwingValue
	{
		float rot1;
		float rot2;
		float amp1;
		float amp2;
		float speed;
		void lerp(const SSwingValue& v1, const SSwingValue& v2, float factor);
	};

	SSwingValue swing_desc[2];
	SSwingValue swing_current;
	float m_time_rot_1;
	float m_time_rot_2;
	float m_time_pos;
	float m_global_time_old;
	Fvector m_detail_camera_position;
	Fmatrix m_detail_full_transform;
	float m_detail_wind_strength;
	int m_detail_benders_count;
	u32 m_detail_animation_frame;
	float m_detail_prev_time;
	Fvector4 m_detail_prev_dir1;
	Fvector4 m_detail_prev_dir2;
	Fvector4 m_detail_grass_pos[16];
	Fvector4 m_detail_grass_dir[16];
	Fvector4 m_detail_grass_prev_pos[16];
	Fvector4 m_detail_grass_prev_dir[16];
public:
	IReader* dtFS;
	DetailHeader dtH;
	DetailSlot* dtSlots; // note: pointer into VFS
	DetailSlot DS_empty;

	// A paged world (level.rsgworld): dtSlots is only a block of kinds and colours that repeats over the world
	// (dtH has its size); height and bare ground come from the loaded pages.
	bool m_world = false;
	u32 m_world_seen = 0; // number of the set of pages
	u32 m_world_kb = 0; // as last logged
	bool m_world_drawn = false; // logged with grass
	DetailSlot DS_world;
	std::vector<std::shared_ptr<const CDB::WorldGrass>> m_world_pages, m_world_old;
	void world_pattern(IReader& slots);
	DetailSlot& world_slot(int sx, int sz, float& low, float& high);
	bool world_refresh(int v_x, int v_z);
	void world_report();

public:
	DetailVec objects;
	vis_list m_visibles [3]; // 0=still, 1=Wave1, 2=Wave2

#ifndef _EDITOR
	xrXRC xrc;
#endif
	//AVO: detail draw raius
	//CacheSlot1 					cache_level1[dm_cache1_line][dm_cache1_line];
	//Slot*							cache		[dm_cache_line][dm_cache_line];	// grid-cache itself
	//svector<Slot*,dm_cache_size>	cache_task;									// non-unpacked slots
	//Slot							cache_pool	[dm_cache_size];				// just memory for slots

#ifdef DETAIL_RADIUS
	CacheSlot1** cache_level1;
	Slot*** cache; // grid-cache itself
	svector<Slot*, dm_max_cache_size> cache_task; // non-unpacked slots
	Slot* cache_pool; // just memory for slots
#else
    CacheSlot1 						cache_level1[dm_cache1_line][dm_cache1_line];
    Slot*							cache[dm_cache_line][dm_cache_line];	// grid-cache itself
    svector<Slot*, dm_cache_size>	cache_task;									// non-unpacked slots
    Slot							cache_pool[dm_cache_size];				// just memory for slots*/
#endif

	int cache_cx;
	int cache_cz;

	PSS poolSI; // pool из которого выделяются SlotItem

	void PrepareVisibility();
	void UpdateVisibleM();
	void FinalizeVisibleDetails();
	void UpdateVisibleS();
public:
#ifdef _EDITOR
	virtual ObjectList* 			GetSnapList		()=0;
#endif

	// Hardware processor
	u32 hw_BatchSize;
#if !defined(USE_DX11)
	ref_geom hw_Geom;
	ID3DVertexBuffer* hw_VB;
	ID3DIndexBuffer* hw_IB;
#endif
	ref_constant hwc_consts;
	ref_constant hwc_wave;
	ref_constant hwc_wind;
	ref_constant hwc_array;
	ref_constant hwc_s_consts;
	ref_constant hwc_s_xform;
	ref_constant hwc_s_array;
	void hw_Load();
	void hw_Load_Geom();
	void hw_Load_Shaders();
	void hw_Unload();
#if defined(USE_DX10) || defined(USE_DX11)
	void UpdateWind();
#endif
#ifdef USE_DX11
	bool BeginFrame();
	bool CanRecordAsync() const;
	bool TexturesReady() const;
	bool PrepareFrame(CBackend& cmd_list);
	u32 Render(CBackend& cmd_list, u32 phase, float fade_distance = 99999.f,
		light* L = nullptr, CDSGraphManager* shadow_graph = nullptr) const;

private:
	// MT_CALC lists the visible slots. The main pass fills the shared buffer and
	// completes the snapshot before scene end publishes it to the sun workers.
	struct DetailFrame
	{
		xr_vector<DetailModelRange> models[3];
		bool share = false;  // r2_detail_shared at the start of the frame
		bool shared = false; // the shared buffer holds this frame's instances
		bool sun = false;    // ... and the ranges for sun cascades that fade from sun_fade_distance
		float sun_fade_distance = 0.f;
		Fvector4 blender_mode, bender_setup, wave_consts;
		Fvector4 wave[2], prev_wave[2], wind[2];
		Fvector4 wind_anim, wind_anim_prev, wind_setup, wind_params;
		int grass_align;
		bool outdoor_visible = false;
	} m_detail_frame;

	// One GPU buffer for all passes of a frame. The main pass records its upload,
	// and its command list is executed before every shadow list that reads it.
	struct SharedInstances
	{
		ID3D11Buffer* upload = nullptr;
		ID3D11Buffer* buffer = nullptr;
		u32 capacity = 0;
		xr_vector<ID3D11ShaderResourceView*> views; // by first element / DetailViewStep
	} m_shared_instances;

	bool ShareInstances(CBackend& cmd_list);
	bool ReserveSharedInstances(u32 count);
	bool CreateSharedView(u32 first);
	void ReleaseSharedInstances();

	struct DetailPass
	{
		bool shadow, local_light;
		float fade_distance, range_sqr;
		Fvector light_position;
	};

	u32 hw_Render_dump(CBackend& cmd_list, const Fvector4& consts, const Fvector4& wave, const Fvector4& wind,
		const Fvector4& prev_wave, const Fvector4& prev_wind, u32 var_id, u32 lod_id, const DetailPass& pass) const;
	void BindShader(CBackend& cmd_list, ShaderElement* element, u32 shader_pass, const Fvector4& consts, const Fvector4& wave,
		const Fvector4& wind, const Fvector4& prev_wave, const Fvector4& prev_wind) const;
	u32 RenderOldFormat(CBackend& cmd_list, const DetailModelRange& model, u32 var_id, const DetailPass& pass) const;
	xr_map<u32, ID3D11ShaderResourceView*> detailSRV_map[RenderContext::ContextCount];
	xr_map<u32, ID3D11Buffer*> detailBuffer_map[RenderContext::ContextCount];
#else
	void hw_Render(CBackend& cmd_list, u32 phase, light* L = nullptr, CDSGraphManager* shadow_graph = nullptr);
#ifdef USE_DX10
	void hw_Render_dump(CBackend& cmd_list, const Fvector4 &consts, const Fvector4 &wave, const Fvector4 &wind, const Fvector4& prev_wave, const Fvector4& prev_wind, u32 var_id, u32 lod_id, u32 phase, light* L = nullptr, CDSGraphManager* shadow_graph = nullptr);
#else	//	USE_DX10
	void hw_Render_dump(CBackend& cmd_list, ref_constant array, u32 var_id, u32 lod_id, u32 c_base, u32 phase, light* L = nullptr, CDSGraphManager* shadow_graph = nullptr);
#endif	//	USE_DX10

#endif

public:
	// get unpacked slot
	DetailSlot& QueryDB(int sx, int sz);

	void cache_Initialize();
	void cache_Update(int sx, int sz, Fvector& view, int limit);
	void cache_Task(int gx, int gz, Slot* D);
	Slot* cache_Query(int sx, int sz);
	void cache_Decompress(Slot* D);
	BOOL cache_Validate();
	// cache grid to world
	int cg2w_X(int x) { return cache_cx - dm_size + x; }
	int cg2w_Z(int z) { return cache_cz - dm_size + (dm_cache_line - 1 - z); }
	// world to cache grid 
	int w2cg_X(int x) { return x - cache_cx + dm_size; }
	int w2cg_Z(int z) { return cache_cz - dm_size + (dm_cache_line - 1 - z); }

	void Load();
	void Unload();
#ifndef USE_DX11
	void Render(CBackend& cmd_list, u32 phase, float pass_fade_distance = 99999.f,
		light* L = nullptr, CDSGraphManager* shadow_graph = nullptr);
#endif

	/// MT stuff
	u32 m_frame_calc;
	xr_atomic_u32 m_frame_rendered;
	xrCriticalSection m_mt_calc_guard;
#ifndef USE_DX11
	xrCriticalSection m_render_guard;
#endif
	void __stdcall MT_CALC();

	CDetailManager();
	virtual ~CDetailManager();
};

extern bool details_reload_pending;
void details_reload(CDetailManager*& D);
