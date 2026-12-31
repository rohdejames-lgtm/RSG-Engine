#include "stdafx.h"
#include "igame_level.h"
#include "igame_persistent.h"

#include "x_ray.h"
#include "std_classes.h"
#include "customHUD.h"
#include "render.h"
#include "gamefont.h"
#include "xrLevel.h"
#include "CameraManager.h"
#include "xr_object.h"
#include "feel_sound.h"
#include "hearing_batch.h"
#include "hearing_ahead.h"
#include "hearing_judge.h"
#include <atomic>
#include "shader_bus.h"

#include "../xrCore/profiler.h"
#include "../xrCore/thread_placement.h"
#include "../xrCore/load_times.h"
#include "rsg_wm14_wall_intact_loader.h"
#include "../xrPhysics/PHPrivateTriListProbe.h"
#include "../xrPhysics/IPHWorld.h"
#include "GameMtlLib.h"
#include <psapi.h>

//#include "securom_api.h"

ENGINE_API IGame_Level* g_pGameLevel = NULL;
extern BOOL g_bLoaded;

// 1: hearing is a phase on several cores. Who hears the sounds of a frame (objects around, distance, rays) and what
// each listener can find out about its sound without changing anything (relation, kind of object) is worked out on 2 to
// 8 threads, by the processor and -max-threads; then the game thread gives the sounds out in the old order, with
// everything that calls scripts or writes. 0: one sound and one listener after the other, as it was
// 2: each listener also decides there what it will make of its sounds. 3: and gets no sound that makes no difference to it
int g_mt_hearing = 2;
// 1: who hears the sounds, the first of the steps above, is worked out beside the start of the frame (hearing_ahead.h), from
// where everybody was when the sounds were taken over: at the end of the last frame, or after this frame's movement if the
// sound task was not done before. Needs mt_hearing and snd_mt_update
int g_mt_hearing_ahead = 1;

namespace
{
	// One sound as SoundEvent_Register found it
	struct heard_source
	{
		ref_sound_data_ptr S;
		Fvector position;
		float range;
		float max_ai_distance;
		float volume;
	};

	// The steps of SoundEvent_Register, see there
	struct hearing_world
	{
		typedef heard_source source;
		typedef ISpatialShared found;
		typedef Feel::Sound* dest;
		typedef Fvector point;

		xr_vector<IGame_Level::_esound_delegate>& events;
		bool leaves_out; // mt_hearing 3
		float loudest; // no sound of this frame arrives louder

		static float least() { return EPS_S; }

		void expect(const heard_source& source) { loudest = _max(loudest, source.volume); }

		bool misses(const heard_source& source, const Feel::Sound* dest, float power) const
		{
			return leaves_out && !source.S->g_userdata &&
				dest->feel_sound_misses(source.S->g_object, source.S->g_type, power, loudest);
		}

		void query(const heard_source& source, xr_vector<ISpatialShared>& R) const
		{
			Fvector bb_size = {source.range, source.range, source.range};
			R.clear(); // q_box leaves it alone while there is no tree
			g_SpatialSpace->q_box(R, 0, STYPE_REACTTOSOUND, source.position, bb_size);
		}

		bool listen(const heard_source& source, const ISpatialShared& spatial, Feel::Sound*& dest, Fvector& at,
		            float& power) const
		{
			dest = spatial->dcast_FeelSound();
			if (0 == dest) return false;
			CObject* CO = spatial->dcast_CObject();
			VERIFY(CO);
			if (CO->getDestroy()) return false;
			at = spatial->spatial.sphere.P;
			return loudness(source, at, power);
		}

		static bool loudness(const heard_source& source, const Fvector& at, float& power)
		{
			float dist = source.position.distance_to(at);
			if (dist > source.max_ai_distance) return false;
			power = (1.f - dist / source.max_ai_distance) * source.volume;
			return true;
		}

		bool occluders() const { return Sound->has_occluders(); }

		Fvector ray_target(const heard_source& source) const
		{
			Fvector target;
			target.random_dir();
			target.mul(0.2f); // dispersion of get_occlusion_to
			target.add(source.position);
			return target;
		}

		float occlusion(const Fvector& at, const Fvector& target) const { return Sound->get_occlusion_ray(at, target); }

		void push(Feel::Sound* dest, const heard_source& source, float power)
		{
			IGame_Level::_esound_delegate D = {dest, source.S, power};
			events.push_back(D);
		}
	};

	// What hearing_ahead asks: the same steps, with everything a worker reads noted before
	struct ahead_world : hearing_world
	{
		CRandom& random; // the task's own row

		ahead_world(const hearing_world& world, CRandom& row) : hearing_world(world), random(row) {}

		static Fbox around(const heard_source& source)
		{
			Fvector size = {source.range, source.range, source.range};
			Fbox box;
			box.setb(source.position, size);
			return box;
		}

		// Around all sounds
		struct region
		{
			Fbox all;

			region() { all.invalidate(); }
			void add(const heard_source& source) { all.merge(around(source)); }

			// There is at least one sound
			void search(xr_vector<ISpatialShared>& R) const
			{
				Fvector center, size;
				all.getcenter(center);
				size.set(_max(all.max.x - center.x, center.x - all.min.x), _max(all.max.y - center.y, center.y - all.min.y),
				         _max(all.max.z - center.z, center.z - all.min.z));
				size.add(EPS_L); // rounding: one too many does not matter, reaches() looks again
				g_SpatialSpace->q_box(R, 0, STYPE_REACTTOSOUND, center, size);
			}
		};

		static bool place(const ISpatialShared& spatial, Fvector& at, float& radius)
		{
			if (!listener(spatial))
				return false;
			at = spatial->spatial.sphere.P;
			radius = spatial->spatial.sphere.R;
			return true;
		}

		// As ISpatial_DB::q_box and listen()
		bool reaches(const heard_source& source, const Fvector& at, float radius, float& power) const
		{
			Fbox ear;
			ear.set(at.x - radius, at.y - radius, at.z - radius, at.x + radius, at.y + radius, at.z + radius);
			return ear.intersect(around(source)) && loudness(source, at, power);
		}

		Fvector ray_target(const heard_source& source) const
		{
			Fvector target;
			target.random_dir(random);
			target.mul(0.2f); // dispersion of get_occlusion_to
			target.add(source.position);
			return target;
		}

		// The first tests of SoundEvent_Register, now that the start is over
		static bool sounds(const heard_source& source)
		{
			if (source.S->g_object && source.S->g_object->getDestroy())
			{
				source.S->g_object = 0;
				return false;
			}
			return 0 != source.S->feedback;
		}

		static Feel::Sound* listener(const ISpatialShared& spatial)
		{
			Feel::Sound* const dest = spatial->dcast_FeelSound(); // 0: deleted
			return dest && !spatial->dcast_CObject()->getDestroy() ? dest : 0;
		}
	};

	// What hearing_judge asks
	struct judge_world
	{
		typedef IGame_Level::_esound_delegate event;
		typedef Feel::sound_facts known;

		static const void* dest(const event& E) { return E.dest; }
		static const void* who(const event& E) { return E.source->g_object; }

		void facts(const event& E, Feel::sound_facts& F, const Feel::sound_facts* same_pair) const
		{
			F = Feel::sound_facts();
			const CObject* const object = E.source->g_object;
			E.dest->feel_sound_facts(object, F, same_pair);
			VERIFY(!F.who || F.who == object);
		}
	};

	// What hearing_listeners asks (mt_hearing 2)
	struct listen_world
	{
		typedef IGame_Level::_esound_delegate event;
		typedef Feel::sound_facts known;
		typedef Feel::sound_given given;
		typedef Feel::Sound* listener;
		unsigned turn;

		static Feel::Sound* dest(const event& E) { return E.dest; }

		static void give(const event& E, Feel::sound_facts& F, Feel::sound_given& G)
		{
			F = Feel::sound_facts();
			G.who = E.source->g_object;
			G.type = E.source->g_type;
			G.power = E.power;
			G.plain = !!E.source->feedback;
			G.voice = E.source->g_userdata ? &*E.source->g_userdata : 0;
			G.facts = &F;
		}

		void judge(Feel::Sound* dest, const Feel::sound_given* sounds, size_t count) const
		{
			dest->feel_sound_judge(sounds, count, turn);
		}
	};

	// The facts of snd_Events, entry for entry. The memory stays, and is not written before a listener writes to it
	class known_facts
	{
		xr_vector<Feel::sound_facts> m_all;
		size_t m_count = 0;

	public:
		size_t size() const { return m_count; }
		Feel::sound_facts* data() { return m_all.data(); }
		Feel::sound_facts& operator[](size_t i) { return m_all[i]; }
		Feel::sound_facts& back() { return m_all[m_count - 1]; }
		void pop_back() { --m_count; }
		void clear() { m_count = 0; }

		void resize(size_t count)
		{
			if (m_all.size() < count)
				m_all.resize(count);
			m_count = count;
		}
	};

	enum { hearing_threads_most = 8 };

	// GameThread lends the Lua state to the collector while it works along in a parallel loop (lua_gc_pace 2)
	struct lua_lent
	{
		lua_lent()
		{
			if (Device.LuaGCBeside)
				Device.LuaGCBeside(true);
		}

		~lua_lent()
		{
			if (Device.LuaGCBeside)
				Device.LuaGCBeside(false);
		}
	};

	// (jobs, body) on the pool; the caller takes part
	struct hearing_parallel
	{
		template <typename Body>
		void operator()(size_t jobs, const Body& body) const
		{
			lua_lent lent;
			xr_parallel_for(size_t(0), jobs, [&body](size_t job) { body(job); });
		}
	};
}

struct IGame_Level::hearing_state
{
	hearing_batch<hearing_world> batch;
	hearing_ahead<ahead_world> ahead; // mt_hearing_ahead
	bool collects_ahead = false; // what the collector collects is for it
	CRandom ahead_random;
	xr_task_group ahead_task;
	std::atomic<DWORD> collector{0}; // the thread between SoundEvent_Collect and SoundEvent_Collected
	known_facts facts; // of snd_Events, entry for entry, while they are given out
	hearing_listeners<listen_world> listeners; // mt_hearing 2
	unsigned turn = 0; // mt_hearing 2: raised whenever a judgement made before may be out of date. Never 0 in use
	void next_turn() { if (!++turn) ++turn; }
};

IGame_Level::IGame_Level()
{
	PROF_EVENT("IGame_Level::IGame_Level", PROF_CAT(Scene));
	m_pCameras = xr_new<CCameraManager>(true);
	g_pGameLevel = this;
	pLevel = NULL;
	bReady = false;
	pCurrentEntity = NULL;
	pCurrentViewEntity = NULL;
	m_hearing = xr_new<hearing_state>();
	Device.DumpResourcesMemoryUsage();
}

//#include "resourcemanager.h"

IGame_Level::~IGame_Level()
{
    if (m_wm14_preview)
        m_wm14_preview->pending_private_probe.reset();
	m_hearing->ahead_task.wait();
	Device.calculate_bones_tasks.wait();
	Device.particle_task.wait();
	Device.secondary_tasks.wait();

	if (Core.ParamsData.test(ECoreParams::nes_texture_storing))
		Device.m_pRender->ResourcesStoreNecessaryTextures();
	xr_delete(pLevel);

	// Render-level unload
    if (m_wm14_preview && !m_wm14_preview->same_storage(ObjectSpace))
        AbortWm14WallIntactLoad("storage_before_unload");
	Render->level_Unload();
    if (m_wm14_preview && !Render->wm14_wall_intact_reader_retired())
        AbortWm14WallIntactLoad("renderer_reader_unload");
	xr_delete(m_pCameras);
	xr_delete(m_hearing);
	// Unregister
	Device.seqParallel.clear_not_free();
	Device.seqRender.Remove(this);
	Device.seqFrame.Remove(this);
	CCameraManager::ResetPP();
	///////////////////////////////////////////
	Sound->set_geometry_occ(NULL);
	Sound->set_handler(NULL);
    if (m_wm14_preview)
    {
        if (!m_wm14_preview->same_storage(ObjectSpace))
            AbortWm14WallIntactLoad("storage_after_unload");
        Msg("[WM14-WALL-INTACT] event=consumers_retired model=%p",
            static_cast<const void*>(m_wm14_preview->model));
    }
	Device.DumpResourcesMemoryUsage();

	u64 m_base = 0, m_lmaps = 0;
	u32 c_base = 0, c_lmaps = 0;
	if (Device.m_pRender)
		Device.m_pRender->ResourcesGetMemoryUsage(m_base, c_base, m_lmaps, c_lmaps);

	Msg("* [ D3D ]: textures[%llu K]", (m_base + m_lmaps) / 1024);
	if (Device.m_pRender)
		Device.m_pRender->ResourcesLogStaging("level left");
}

void IGame_Level::net_Stop()
{
    if (m_wm14_preview)
        m_wm14_preview->pending_private_probe.reset();
    for (int i = 0; i < 6; i++)
    {
        Objects.Update(false);
        Objects.ProcessDestroyQueue();
    }
		
	// Destroy all objects
	Objects.Unload();
	IR_Release();

	bReady = false;
}

//-------------------------------------------------------------------------------------------
//extern CStatTimer tscreate;
void __stdcall _sound_event(ref_sound_data_ptr S, float range)
{
	if (g_pGameLevel && S && S->feedback) g_pGameLevel->SoundEvent_Register(S, range);
}

static void __stdcall build_callback(Fvector* V, int Vcnt, CDB::TRI* T, int Tcnt, void* params)
{
	g_pGameLevel->Load_GameSpecific_CFORM(T, Tcnt);
}

[[noreturn]] void IGame_Level::AbortWm14WallIntactLoad(LPCSTR reason, LPCSTR input)
{
    string256 diagnostic;
    xr_sprintf(diagnostic, "! [WM14-WALL-INTACT] event=reject reason=%s input=%s\n",
        reason, input ? input : "-");
    OutputDebugStringA(diagnostic);
    Log(diagnostic);
    xrLogger::FlushLog();
    TerminateProcess(GetCurrentProcess(), 3);
    std::abort();
}

CStreamReader* IGame_Level::OpenWm14WallIntactGeometry(bool alternate)
{
    using namespace rsg_wm14_preview;
    if (!m_wm14_preview)
        AbortWm14WallIntactLoad("renderer_without_pins");
    const auto index = alternate ? geomx : geom;
    const u64 bytes = cohort[index].size;
    auto* reader = xr_new<CStreamReader>();
    reader->construct(m_wm14_preview->mappings[index].handle, 0, bytes, bytes, 1024 * 1024);
    return reader;
}

xrCriticalSection lloadcs;
namespace
{
bool is_wm14_wall_intact_level(u32 id)
{
    return !g_dedicated_server && !Core.ParamsData.test(ECoreParams::rsg_outlands_junction) &&
        id < pApp->Levels.size() && pApp->Levels[id].folder &&
        std::string_view(pApp->Levels[id].folder) == "wm14_st_clairsville\\";
}
}

bool IGame_Level::WantsWm14WallIntactLoad(u32 id) const
{
#ifndef RSG_TEST
    return false; // WM14 preview is test-only
#else
    if (!is_wm14_wall_intact_level(id))
        return false;
    const rsg_wm14_preview::detail::Arguments argv;
    using namespace rsg_wm14_preview::detail;
    return opt_in_count(argv) != 0 || opt_in_count(argv, mounted_flag) != 0;
#endif
}

void IGame_Level::RunWm14MountedPrivateSphereProbe()
{
    if (!m_wm14_preview || !m_wm14_preview->pending_private_probe)
        return;

    auto& model = m_wm14_preview->pending_private_probe;
    if (g_pGameLevel != this || !IsLoadingEventWriter() || Device.isRendering ||
        !physics_world() || !m_wm14_preview->same_storage(ObjectSpace) ||
        !rsg_wm14_preview::mounted_material_library_matches() || PGMLib != &GMLib)
    {
        model.reset();
        AbortWm14WallIntactLoad("mounted_private_probe_state");
    }

    int contacts;
    try
    {
        // Above the checked west floor ray hit at x=-2253.125, z=-101.25.
        const Fvector center = Fvector().set(-2253.125f, 160.45f, -101.25f);
        contacts = PHProbePrivateTriListSphere(*model, center, 0.3f);
    }
    catch (...)
    {
        model.reset();
        AbortWm14WallIntactLoad("mounted_private_probe_exception");
    }

    PROCESS_MEMORY_COUNTERS memory{};
    memory.cb = sizeof(memory);
    const BOOL memory_measured = K32GetProcessMemoryInfo(GetCurrentProcess(), &memory, memory.cb);
    model.reset();
    if (!memory_measured || memory.PeakWorkingSetSize == 0)
        AbortWm14WallIntactLoad("mounted_private_probe_memory");
    if (contacts <= 0 || !m_wm14_preview->same_storage(ObjectSpace))
        AbortWm14WallIntactLoad("mounted_private_probe_contact_or_storage");
    Msg("[WM14-MOUNTED-CROSSING] event=private_sphere_model_discarded contacts=%d "
        "center_x=-2253.125 center_y=160.45 center_z=-101.25 radius=0.3 "
        "working_set_bytes=%llu peak_working_set_bytes=%llu", contacts,
        static_cast<unsigned long long>(memory.WorkingSetSize),
        static_cast<unsigned long long>(memory.PeakWorkingSetSize));
}

bool IGame_Level::Load(u32 dwNum)
{
	PROF_EVENT("IGame_Level::Load", PROF_CAT(Scene));
	xrCriticalSectionGuard guard(&lloadcs);
	if (bReady) return TRUE;
	load_times::step load_time("level");
	extern xr_task_group prefetch_task;
#if XRCORE_PROFILER == PROFILER_OPTICK
	{
		PROF_EVENT("IGame_Level::Load prefetch wait", PROF_CAT(Wait));
		prefetch_task.wait();
	}
#else
	{
		load_times::step time("wait for the prefetch of models");
		prefetch_task.wait();
	}
#endif
	//SECUROM_MARKER_PERFORMANCE_ON(10)

	// Initialize level data
	pApp->Level_Set(dwNum);

    using namespace rsg_wm14_preview;
    std::unique_ptr<LoadPins> preview;
    bool mounted = false;
#ifdef RSG_TEST // WM14 gate
    if (is_wm14_wall_intact_level(dwNum))
    {
        auto pins = std::make_unique<LoadPins>();
        const auto owner = check_owner_envelope(dwNum, pins->owner);
        if (owner == OwnerEnvelope::rejected)
            AbortWm14WallIntactLoad("owner_envelope");
        mounted = owner == OwnerEnvelope::mounted;
        if (owner == OwnerEnvelope::matched || mounted)
        {
            // Preserve the gate's read order. A later predicate can be unsafe to read
            // without the earlier ownership checks, particularly the render state.
            constexpr int unobserved = -1;
            const bool preview_present = m_wm14_preview != nullptr;
            const int level_is_current = preview_present ? unobserved : int(g_pGameLevel == this);
            const int loading_event_writer = level_is_current == 1 ? int(IsLoadingEventWriter()) : unobserved;
            const int rendering = loading_event_writer == 1 ? int(Device.isRendering) : unobserved;
            if (preview_present || level_is_current != 1 || loading_event_writer != 1 || rendering != 0)
            {
                Msg("[WM14-LEVEL-WRITER] preview_present=%d level_is_current=%d loading_event_writer=%d rendering=%d",
                    preview_present, level_is_current, loading_event_writer, rendering);
                AbortWm14WallIntactLoad("level_writer");
            }
            if (mounted && !pins->authorize_mounted_owner())
                AbortWm14WallIntactLoad("mounted_finalized_intent");
            if (mounted && !pins->pin_mounted_assets())
                AbortWm14WallIntactLoad("mounted_asset_pin");
            if (!no_split(pins->owner.level, "level.geom2") || !no_split(pins->owner.level, "level.geomx2"))
                AbortWm14WallIntactLoad("unexpected_geometry_split");
            for (size_t i = 0; i < cohort.size(); ++i)
            {
                if (!pins->pin(static_cast<InputIndex>(i)))
                    AbortWm14WallIntactLoad("asset_pin", cohort[i].name);
                // CFORM uses the staging code's full digest on the actual IReader.
                // The level stream is hashed below on its own live view.
                if (i != cform && i != level_stream)
                {
                    const View view(&pins->mappings[i]);
                    if (!hash_matches(view.data, cohort[i]))
                        AbortWm14WallIntactLoad("asset_sha256", cohort[i].name);
                }
            }
            if (!pins->renderer_receipt.open(pins->owner.app + L"\\ohio-west-lod.ownership", false))
                AbortWm14WallIntactLoad("renderer_receipt");
            if (LPCSTR reason = Render->wm14_wall_intact_preflight())
                AbortWm14WallIntactLoad(reason);
            preview = std::move(pins);
        }
    }
#endif

	string_path temp;
	if (!FS.exist(temp, "$level$", "level.ltx"))
		Debug.fatal(DEBUG_INFO, "Can't find level configuration file '%s'.", temp);
	pLevel = xr_new<CInifile>(temp);

	// Open
	// g_pGamePersistent->LoadTitle ("st_opening_stream");
	g_pGamePersistent->LoadTitle();
    const View level_view(preview ? &preview->mappings[level_stream] : nullptr);
    IReader owned_stream(level_view.data, preview ? cohort[level_stream].size : 0, 0);
    if (preview)
    {
        if (!hash_matches(level_view.data, cohort[level_stream]))
            AbortWm14WallIntactLoad("asset_sha256", cohort[level_stream].name);
        if (!has_sector_zero(owned_stream))
            AbortWm14WallIntactLoad("renderer_sector_zero");
    }
    IReader* LL_Stream = preview ? &owned_stream : FS.r_open("$level$", "level");
	IReader& fs = *LL_Stream;

	// Header
	hdrLEVEL H;
	fs.r_chunk_safe(fsL_HEADER, &H, sizeof(H));
	R_ASSERT2(XRCL_PRODUCTION_VERSION == H.XRLC_version, "Incompatible level version.");

	// CForms
	// g_pGamePersistent->LoadTitle ("st_loading_cform");
	g_pGamePersistent->LoadTitle();
	{
		load_times::step time("collision geometry (level.cform)");
        if (preview)
        {
            m_hearing->ahead_task.wait();
            Device.calculate_bones_tasks.wait();
            Device.particle_task.wait();
            Device.secondary_tasks.wait();
            const View cform_view(&preview->mappings[cform]);
            if (!cform_view.data)
                AbortWm14WallIntactLoad("cform_view");
            IReader cform_reader(cform_view.data, cohort[cform].size, 0);
            const unsigned char* overlay = mounted ? preview->overlay_bytes.data() : nullptr;
            const size_t overlay_size = mounted ? preview->overlay_bytes.size() : 0;
            auto* pending_probe = mounted ? &preview->pending_private_probe : nullptr;
            if (!LoadWm14WallIntactCollision(cform_reader, preview->paths[wmt].c_str(), true, overlay,
                overlay_size, pending_probe))
                AbortWm14WallIntactLoad("collision_stage");
            preview->model = ObjectSpace.GetStaticModel();
            preview->vertices = ObjectSpace.GetStaticModel()->get_verts();
            preview->triangles = ObjectSpace.GetStaticModel()->get_tris();
            m_wm14_preview = std::move(preview);
            Msg("[WM14-WALL-INTACT] event=collision_published model=%p vertices=%u faces=%u sector=0 r4=pending",
                static_cast<const void*>(m_wm14_preview->model),
                ObjectSpace.GetStaticModel()->get_verts_count(), ObjectSpace.GetStaticModel()->get_tris_count());
        }
        else
            ObjectSpace.Load( [](Fvector* V, int Vcnt, CDB::TRI* T, int Tcnt, void* params){g_pGameLevel->Load_GameSpecific_CFORM(T, Tcnt);});
	}
	//Sound->set_geometry_occ ( &Static );
	Sound->set_geometry_occ(ObjectSpace.GetStaticModel());
	Sound->set_handler(_sound_event);

	pApp->LoadSwitch();


	// HUD + Environment
	if (!g_hud)
		g_hud = (CCustomHUD*)NEW_INSTANCE(CLSID_HUDMANAGER);

	// Render-level Load
	{
		load_times::step time("renderer");
		Render->level_Load(LL_Stream);
        if (m_wm14_preview)
        {
            if (!m_wm14_preview->same_storage(ObjectSpace))
                AbortWm14WallIntactLoad("storage_after_renderer");
            if (!Render->wm14_wall_intact_lod_armed())
                AbortWm14WallIntactLoad("renderer_lod_not_armed");
            Msg("[WM14-WALL-INTACT] event=renderer_armed model=%p",
                static_cast<const void*>(m_wm14_preview->model));
        }
	}
	// tscreate.FrameEnd ();
	// Msg ("* S-CREATE: %f ms, %d times",tscreate.result,tscreate.count);

	// Objects
	{
		load_times::step time("weather mods, AI map if not there yet, object list");
		g_pGamePersistent->Environment().mods_load();
		R_ASSERT(Load_GameSpecific_Before());
		Objects.Load();
	}
	//. ANDY R_ASSERT (Load_GameSpecific_After ());

	// Done
	if (!m_wm14_preview)
		FS.r_close(LL_Stream);
	bReady = true;
	if (!g_dedicated_server) IR_Capture();
#ifndef DEDICATED_SERVER
	Device.seqRender.Add(this);
#endif

	Device.seqFrame.Add(this);

	ShaderBus::level_loaded();
	ShaderBus::dump();

	//SECUROM_MARKER_PERFORMANCE_OFF(10)

	return true;
}

#ifndef _EDITOR
#include "../xrCPU_Pipe/ttapi.h"
#endif

int psNET_DedicatedSleep = 5;

void IGame_Level::OnRender()
{
#ifndef DEDICATED_SERVER
	// if (_abs(Device.fTimeDelta)<EPS_S) return;

#ifdef _GPA_ENABLED
    TAL_ID rtID = TAL_MakeID( 1 , Core.dwFrame , 0);
    TAL_CreateID( rtID );
    TAL_BeginNamedVirtualTaskWithID( "GameRenderFrame" , rtID );
    TAL_Parami( "Frame#" , Device.dwFrame );
    TAL_EndVirtualTask();
#endif // _GPA_ENABLED

	// Level render, only when no client output required
	if (!g_dedicated_server)
	{
		{
			PROF_EVENT("IGame_Level::OnRender: Calculate", PROF_CAT(Rendering));
			Render->Calculate();
		}
		{
			PROF_EVENT("IGame_Level::OnRender: Render", PROF_CAT(Rendering));
			Render->Render();
		}
	}
	else
	{
		Sleep(psNET_DedicatedSleep);
	}

#ifdef _GPA_ENABLED
    TAL_RetireID( rtID );
#endif // _GPA_ENABLED

	// Font
	// pApp->pFontSystem->SetSizeI(0.023f);
	// pApp->pFontSystem->OnRender ();
#endif
}

void IGame_Level::OnFrame()
{
	PROF_EVENT("IGame_Level::OnFrame", PROF_CAT(GameLogic));
	// Log ("- level:on-frame: ",u32(Device.dwFrame));
	// if (_abs(Device.fTimeDelta)<EPS_S) return;

	// Update all objects
	VERIFY(bReady);
	Objects.Update(false);
	g_hud->OnFrame();

	// Ambience
	if (Sounds_Random.size() && (Device.dwTimeGlobal > Sounds_Random_dwNextTime))
	{
		Sounds_Random_dwNextTime = Device.dwTimeGlobal + ::Random.randI(10000, 20000);
		Fvector pos;
		pos.random_dir().normalize().mul(::Random.randF(30, 100)).add(Device.vCameraPosition);
		int id = ::Random.randI(Sounds_Random.size());
		if (Sounds_Random_Enabled)
		{
			Sounds_Random[id].play_at_pos(0, pos, 0);
			Sounds_Random[id].set_volume(1.f);
			Sounds_Random[id].set_range(10, 200);
		}
	}
}

// ==================================================================================================

void CServerInfo::AddItem(LPCSTR name_, LPCSTR value_, u32 color_)
{
	shared_str s_name(name_);
	AddItem(s_name, value_, color_);
}

void CServerInfo::AddItem(shared_str& name_, LPCSTR value_, u32 color_)
{
	SItem_ServerInfo it;
	// shared_str s_name = CStringTable().translate( name_ );

	// xr_strcpy( it.name, s_name.c_str() );
	xr_strcpy(it.name, name_.c_str());
	xr_strcat(it.name, " = ");
	xr_strcat(it.name, value_);
	it.color = color_;

	if (data.size() < max_item)
	{
		data.push_back(it);
	}
}

void IGame_Level::SetEntity(CObject* O)
{
	if (pCurrentEntity)
		pCurrentEntity->On_LostEntity();

	if (O)
		O->On_SetEntity();

	pCurrentEntity = pCurrentViewEntity = O;
}

void IGame_Level::SetViewEntity(CObject* O)
{
	if (pCurrentViewEntity)
		pCurrentViewEntity->On_LostEntity();

	if (O)
		O->On_SetEntity();

	pCurrentViewEntity = O;
}

void IGame_Level::SoundEvent_Collect()
{
	if (g_mt_hearing)
		m_hearing->collector.store(GetCurrentThreadId());
}

void IGame_Level::SoundEvent_Collected()
{
	if (m_hearing->collector.load() == GetCurrentThreadId())
		m_hearing->collector.store(0);
	if (m_hearing->batch.empty() && m_hearing->ahead.empty())
		return;

	PROF_EVENT("IGame_Level::SoundEvent_Collected", PROF_CAT(Audio));
	hearing_world world = {snd_Events, g_mt_hearing >= 3, 0.f};
	if (world.leaves_out)
		for (size_t i = 0; i < snd_Events.size(); ++i)
			world.loudest = _max(world.loudest, snd_Events[i].power);
	if (!m_hearing->ahead.empty())
	{
		// No worker was free: here
		hearing_ahead_work();
		if (!m_hearing->ahead.ready())
			m_hearing->ahead_task.wait();
		ahead_world after(world, m_hearing->ahead_random);
		m_hearing->ahead.expect(after);
		m_hearing->batch.expect(after);
		m_hearing->ahead.finish(after);
		world.loudest = after.loudest;
	}
	if (m_hearing->batch.empty())
		return;
	const unsigned threads = CPU::ParallelThreads(hearing_threads_most);
	m_hearing->batch.run(world, [threads](size_t count, const auto& body)
	{
		hearing_jobs(count, threads, hearing_parallel(), body);
	});
}

// A task beside the start of the frame, or the game thread when that task has not begun
void IGame_Level::hearing_ahead_work()
{
	PROF_EVENT("IGame_Level::hearing_ahead_work", PROF_CAT(Audio));
	xr_vector<_esound_delegate> none; // events come with finish()
	const hearing_world world = {none, false, 0.f};
	ahead_world here(world, m_hearing->ahead_random);
	// Not all of them: the start has parallel phases of its own. The Lua state is not lent, the main thread runs scripts
	const unsigned threads = _max(1u, CPU::ParallelThreads(hearing_threads_most) / 2);
	m_hearing->ahead.work(here, [threads](size_t count, const auto& body)
	{
		hearing_jobs(count, threads, [](size_t jobs, const auto& job)
		{
			xr_parallel_for(size_t(0), jobs, [&job](size_t i) { job(i); });
		}, body);
	});
}

void IGame_Level::SoundEvent_Ahead()
{
	// ahead.empty(): those of the last frame were given out, as always
	if (!g_mt_hearing_ahead || !g_mt_hearing || !g_bLoaded || !::Sound || !m_hearing->ahead.empty())
		return;

	PROF_EVENT("IGame_Level::SoundEvent_Ahead", PROF_CAT(Audio));
	m_hearing->collects_ahead = true;
	m_hearing->collector.store(GetCurrentThreadId());
	::Sound->update_results(true);
	m_hearing->collector.store(0);
	m_hearing->collects_ahead = false;
	if (m_hearing->ahead.empty())
		return; // nothing to hear, or the sound task is still at work: SoundEvent_Collected finds it

	m_hearing->ahead.begin();
	m_hearing->ahead_task.run([this]() { hearing_ahead_work(); });
}

void IGame_Level::SoundEvent_Register(ref_sound_data_ptr S, float range)
{
	PROF_EVENT("IGame_Level::SoundEvent_Register", PROF_CAT(Audio));
	if (!g_bLoaded) return;
	if (!S) return;
	if (S->g_object && S->g_object->getDestroy())
	{
		S->g_object = 0;
		return;
	}
	if (0 == S->feedback) return;

	clamp(range, 0.1f, 500.f);

	const CSound_params* p = S->feedback->get_params();
	Fvector snd_position = p->position;
	if (S->feedback->is_2D())
	{
		snd_position.add(Sound->listener_position());
	}

	VERIFY(p && _valid(range));
	range = _min(range, p->max_ai_distance);
	VERIFY(_valid(snd_position));
	VERIFY(_valid(p->max_ai_distance));
	VERIFY(_valid(p->volume));

	if (m_hearing->collector.load(std::memory_order_relaxed) == GetCurrentThreadId())
	{
		heard_source source = {S, snd_position, range, p->max_ai_distance, p->volume};
		if (m_hearing->collects_ahead)
			m_hearing->ahead.add(source);
		else
			m_hearing->batch.add(source);
		return;
	}

	// Query objects
	Fvector bb_size = {range, range, range};
	{
		PROF_EVENT("Sound: hearing spatial query", PROF_CAT(Audio));
		g_SpatialSpace->q_box(snd_ER, 0, STYPE_REACTTOSOUND, snd_position, bb_size);
	}

	// Iterate
	auto it = snd_ER.begin();
	auto end = snd_ER.end();
	for (; it != end; it++)
	{
		Feel::Sound* L = (*it)->dcast_FeelSound();
		if (0 == L) continue;
		CObject* CO = (*it)->dcast_CObject();
		VERIFY(CO);
		if (CO->getDestroy()) continue;

		// Energy and signal
		VERIFY(_valid((*it)->spatial.sphere.P));
		float dist = snd_position.distance_to((*it)->spatial.sphere.P);
		if (dist > p->max_ai_distance) continue;
		VERIFY(_valid(dist));
		VERIFY2(!fis_zero(p->max_ai_distance), S->handle->file_name());
		float Power = (1.f - dist / p->max_ai_distance) * p->volume;
		VERIFY(_valid(Power));
		if (Power > EPS_S)
		{
			float occ = Sound->get_occlusion_to((*it)->spatial.sphere.P, snd_position);
			VERIFY(_valid(occ));
			Power *= occ;
			if (Power > EPS_S)
			{
				_esound_delegate D = {L, S, Power};
				snd_Events.push_back(D);
			}
		}
	}
	snd_ER.clear_not_free();
}

void IGame_Level::SoundEvent_Dispatch()
{
	PROF_EVENT("IGame_Level::SoundEvent_Dispatch", PROF_CAT(Audio));
	// mt_hearing: the facts of all events first, on several cores. Nothing changes meanwhile: this thread works along
	known_facts& facts = m_hearing->facts;
	facts.clear();
	m_hearing->next_turn();
	const bool listeners_judge = g_mt_hearing >= 2;
	if (listeners_judge && !snd_Events.empty())
	{
		PROF_EVENT("IGame_Level::SoundEvent_Dispatch judge", PROF_CAT(Audio));
		SoundEvent_BeforeJudging();
		facts.resize(snd_Events.size());
		listen_world world;
		world.turn = m_hearing->turn;
		m_hearing->listeners.run(world, snd_Events.data(), facts.data(), snd_Events.size(),
		                         CPU::ParallelThreads(hearing_threads_most), hearing_parallel());
	}
	else if (g_mt_hearing && !snd_Events.empty())
	{
		PROF_EVENT("IGame_Level::SoundEvent_Dispatch facts", PROF_CAT(Audio));
		facts.resize(snd_Events.size());
		hearing_judge<judge_world>::run(judge_world(), snd_Events.data(), facts.data(), snd_Events.size(),
		                                CPU::ParallelThreads(hearing_threads_most), hearing_parallel());
	}

	while (!snd_Events.empty())
	{
		_esound_delegate& D = snd_Events.back();
		VERIFY(D.dest && D.source);
		if (D.source->feedback)
		{
			// The facts belong to the events as long as there are as many: a listener that is destroyed takes its
			// entries out of both (SoundEvent_OnDestDestroy)
			if (facts.size() == snd_Events.size())
			{
				// As it was judged: nothing is called that could let the lists change, so nothing has to be copied
				if (listeners_judge && facts.back().who == D.source->g_object)
				{
					facts.back().now = m_hearing->turn;
					if (D.dest->feel_sound_take(
						D.source->g_object,
						D.source->g_type,
						D.source->g_userdata,
						D.source->feedback->is_2D() ? Device.vCameraPosition : D.source->feedback->get_params()->position,
						D.power,
						facts.back()
					))
					{
						facts.pop_back();
						snd_Events.pop_back();
						continue;
					}
				}
				Feel::sound_facts known = facts.back(); // a copy: the listener may let the list change
				if (known.who != D.source->g_object)
					known = Feel::sound_facts();
				known.now = listeners_judge ? m_hearing->turn : 0;
				if (D.dest->feel_sound_judged(
					D.source->g_object,
					D.source->g_type,
					D.source->g_userdata,

					D.source->feedback->is_2D() ? Device.vCameraPosition : D.source->feedback->get_params()->position,
					D.power,
					known
				))
					m_hearing->next_turn();
			}
			else
			{
				D.dest->feel_sound_new(
					D.source->g_object,
					D.source->g_type,
					D.source->g_userdata,

					D.source->feedback->is_2D() ? Device.vCameraPosition : D.source->feedback->get_params()->position,
					D.power
				);
				m_hearing->next_turn();
			}
		}
		if (facts.size() == snd_Events.size())
			facts.pop_back();
		snd_Events.pop_back();
	}
	facts.clear();
}

// Lain: added
void IGame_Level::SoundEvent_OnDestDestroy(Feel::Sound* obj)
{
	PROF_EVENT("IGame_Level::SoundEvent_OnDestDestroy", PROF_CAT(Audio));
	struct rem_pred
	{
		rem_pred(Feel::Sound* obj) : m_obj(obj)
		{
		}

		bool operator ()(const _esound_delegate& d)
		{
			return d.dest == m_obj;
		}

	private:
		Feel::Sound* m_obj;
	};

	known_facts& facts = m_hearing->facts;
	if (facts.size() == snd_Events.size())
	{
		size_t kept = 0;
		for (size_t i = 0; i < snd_Events.size(); ++i)
			if (snd_Events[i].dest != obj)
				facts[kept++] = facts[i];
		facts.resize(kept);
	}
	snd_Events.erase(std::remove_if(snd_Events.begin(), snd_Events.end(), rem_pred(obj)),
	                 snd_Events.end());
}
