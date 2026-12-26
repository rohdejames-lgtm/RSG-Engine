#include "stdafx.h"
#include "EngineThreading.h"
#include "prof_sampler.h"
#include "frame_log.h"
#include "job_thread.h"
#include "../xrCore/thread_placement.h"
#include "../xrCore/frame_loads.h"
#include <atomic>
#include "CustomHUD.h"
#include "IGame_Persistent.h"
#include "IGame_Level.h"
#include "Rain.h"
#include "../../xrCDB/ISpatial.h"
#include "../../xrCDB/Frustum.h"
#include "Render.h"
#include "Irenderable.h"
#include "../../Include/xrRender/Kinematics.h"
#include "../../Include/xrRender/KinematicsAnimated.h"

BOOL mt_Scheduler = TRUE;
BOOL mt_SchedulerRT = FALSE;

namespace
{
// Stamps a task body into the perf hub's frame record while the hub reads it
struct task_stamp
{
	u64* span;

	task_stamp(u32 task) : span(Device.frame_record_on ? Device.frame_record.task[task] : nullptr)
	{
		if (span)
			span[0] = CPU::QPC();
	}

	~task_stamp()
	{
		if (span)
			span[1] = CPU::QPC();
	}
};
}

void XRay::Engine::PreRenderThread()
{
	PROF_THREAD("Secondary Task 1");
	task_stamp stamp(CRenderDevice::FrameRecord::task_pre_render);
	frame_log::span logged(frame_log::stamps::pre_render);

	if (g_pGamePersistent && g_pGamePersistent->pEnvironment && g_pGamePersistent->pEnvironment->eff_Rain)
	{
		PROF_EVENT("CEffect_Rain::UpdateItems", PROF_CAT(VFX));
		g_pGamePersistent->pEnvironment->eff_Rain->UpdateItems();
	}
}

void XRay::Engine::ParticleThread()
{
	PROF_THREAD("Particle Task");
	task_stamp stamp(CRenderDevice::FrameRecord::task_particles);
	frame_log::span logged(frame_log::stamps::particles);

	if (g_pGamePersistent && Device.ParticleWorkerCallback)
	{
		PROF_EVENT("Process Particles", PROF_CAT(VFX));
		Device.ParticleWorkerCallback();
	}
}

void XRay::Engine::PreRenderPostTransformsThread()
{
    PROF_THREAD("Secondary Task 1.1");
    task_stamp stamp(CRenderDevice::FrameRecord::task_parallel_render);
    frame_log::span logged(frame_log::stamps::parallel_render);
    {
        PROF_EVENT("seqParallelRender", PROF_CAT(Rendering));
        for (auto& it : Device.seqParallelRender)
            it();
    }
}

extern BOOL mt_calc_bones;
extern ENGINE_API int mt_bones_no_wait;

struct SpatialSnapshot
{
	ISpatialShared ptr;
	IRenderable* pRenderable;
	IKinematics* pKin;
	float distSq;

	SpatialSnapshot(ISpatialShared _ptr, IRenderable* _pRenderable, IKinematics* _pKin, float _distSq) :
		ptr(_ptr), pRenderable(_pRenderable), pKin(_pKin), distSq(_distSq) {};
};
void XRay::Engine::CalculateBonesThread()
{
	PROF_THREAD("Secondary Task 3");
	task_stamp stamp(CRenderDevice::FrameRecord::task_bones);
	frame_log::span logged(frame_log::stamps::bones);

	PROF_EVENT("CalculateBones", PROF_CAT(Animation));

	if (!g_SpatialSpace) return;
	if (Device.Paused()) return;
	if (!psDeviceFlags.test(rsDrawDynamic)) return;
	if (!g_pGameLevel || !g_pGameLevel->bReady) return;
	if (!g_pGameLevel->CurrentEntity()) return;

	static CFrustum ViewBase;
	ViewBase.CreateFromMatrix(Device.mFullTransform_saved, FRUSTUM_P_LRTB | FRUSTUM_P_FAR);

	static xr_vector<ISpatialShared> spatials = {};
    spatials.clear();
	g_SpatialSpace->q_sphere(
		spatials,
		ISpatial_DB::O_ORDERED,
		STYPE_RENDERABLE + STYPE_RENDERABLESHADOW + STYPE_PARTICLE + STYPE_LIGHTSOURCE,
		Device.vCameraPosition_saved,
		g_pGamePersistent->Environment().CurrentEnv->fog_distance
	);

	static xr_vector<SpatialSnapshot> spatialsSnapshot;
	spatialsSnapshot.clear();
	{
		for (const ISpatialShared& spatial : spatials)
		{
			if (!spatial)
				continue;

			float distSq = Device.vCameraPosition_saved.distance_to_sqr(spatial->spatial.sphere.P);
			if (!ViewBase.testSphere_dirty(spatial->spatial.sphere.P, spatial->spatial.sphere.R))
			{
				if (distSq > 62500.f)//250 m
					continue;
			}
				
			spatial->spatial_updatesector();

			if
			(
				(spatial->spatial.type & (STYPE_PARTICLE | STYPE_LIGHTSOURCE)) ||
				!(spatial->spatial.type & (STYPE_RENDERABLE | STYPE_RENDERABLESHADOW))
			)
				continue;

			auto renderable = spatial->dcast_Renderable();
			if (!(renderable && renderable->renderable.visual))
				continue;

			IKinematics* pKin = renderable->renderable.visual->dcast_PKinematics();
			if (!pKin)
				continue;

			spatialsSnapshot.emplace_back(spatial, renderable, pKin, distSq);
		}
	}

	static auto sortFunc = [](const SpatialSnapshot& _1, const SpatialSnapshot& _2) noexcept
	{
		return _1.distSq < _2.distSq;
	};
	std::sort(spatialsSnapshot.begin(), spatialsSnapshot.end(), sortFunc);

	// mt_bones_no_wait: the objects other threads were busy with, for the end
	const bool no_wait = mt_bones_no_wait != 0;
	static xr_vector<IRenderable*> busy;
	busy.clear();
	const auto finish_busy = []()
	{
		PROF_EVENT("CalculateBones: busy ones", PROF_CAT(Animation));
		for (IRenderable* renderable : busy)
			renderable->renderable_Pose(true);
	};

#ifndef DEBUG
	// mt_calc_bones 2: every skeleton is a job of its own. So it is with mt_bones_no_wait too, because the settings GAMMA brings
	// have "mt_calc_bones 1"
	if ((mt_calc_bones == 2 || no_wait) && spatialsSnapshot.size() >= 8)
	{
		// The end of an animation can call Lua, move physics or replace the model, so tracks stay on one thread
		static const auto skeleton = [](const SpatialSnapshot& snapshot) -> IKinematics*
		{
			// Not snapshot.pKin: the end of an animation may have replaced the model
			auto renderable = snapshot.ptr->dcast_Renderable();
			return renderable && renderable->renderable.visual
				? renderable->renderable.visual->dcast_PKinematics() : nullptr;
		};
		for (auto& snapshot : spatialsSnapshot)
		{
			if (no_wait && snapshot.pRenderable->renderable_Posed())
			{
				snapshot.pKin = nullptr;
				continue;
			}
			xrCriticalSectionTryGuard at_once(&snapshot.pRenderable->renderable_lock);
			if (no_wait && !at_once.owns_lock())
			{
				busy.push_back(snapshot.pRenderable);
				snapshot.pKin = nullptr;
				continue;
			}
			xrCriticalSectionGuard guard(&snapshot.pRenderable->renderable_lock);
			IKinematics* pKin = skeleton(snapshot);
			IKinematicsAnimated* animated = pKin ? pKin->dcast_PKinematicsAnimated() : nullptr;
			if (!animated)
				continue;

			if (animated->GetUpdateTracksCalback())
			{
				// May ask to be called again and moves physics, so this one is calculated here
				pKin->CalculateBones(TRUE);
				snapshot.pKin = nullptr;
				continue;
			}

			animated->UpdateTracks();
		}

		xr_parallel_for(size_t(0), size_t(spatialsSnapshot.size()), [no_wait](size_t i)
		{
			if (!spatialsSnapshot[i].pKin)
				return;
			if (no_wait)
			{
				// Tracks are up to date and there is no callback: only the pose is left
				if (spatialsSnapshot[i].pRenderable->renderable_TryPose(true))
					spatialsSnapshot[i].pKin = nullptr;
				return;
			}
			xrCriticalSectionGuard guard(&spatialsSnapshot[i].pRenderable->renderable_lock);
			if (IKinematics* pKin = skeleton(spatialsSnapshot[i]))
				pKin->CalculateBones(TRUE);
		});
		if (no_wait)
		{
			for (auto& snapshot : spatialsSnapshot)
				if (snapshot.pKin)
					busy.push_back(snapshot.pRenderable);
			finish_busy();
		}
		return;
	}
#endif

	if (no_wait)
	{
		for (const auto& snapshot : spatialsSnapshot)
			if (!snapshot.pRenderable->renderable_TryPose(true))
				busy.push_back(snapshot.pRenderable);
		finish_busy();
		return;
	}

	for (const auto& snapshot : spatialsSnapshot)
	{
		xrCriticalSectionGuard guard(&snapshot.pRenderable->renderable_lock);
		snapshot.pKin->CalculateBones(TRUE);
	}
}

extern BOOL psLua_ParallelGC;
int psLua_ParallelGC_CallAmount = 25;
int psLua_GCBudget = 0; // lua_gc_budget_us, 0 = off
int psLua_GCPace = 2; // lua_gc_pace
void XRay::Engine::GameThread()
{
	PROF_THREAD("Secondary Task 2")
	task_stamp stamp(CRenderDevice::FrameRecord::task_game);
	prof_sampler::game_scope sampled;
	frame_loads::game_scope loads;
	using frame_log::stamps;
	auto& marks = frame_log::current.game;
	frame_log::mark(marks[stamps::game_begin]);
	if (frame_log::on)
		frame_log::current.game_cache = CPU::CurrentCache();
	CTimer worked;
	worked.Start();
		
	// we has granted permission to execute
	if (g_hud)
	{
		PROF_EVENT("g_hud OnFrameMT", PROF_CAT(UI));
		g_hud->OnFrameMT();
	}

	// snd_mt_update: what the sound task of the last frame found, so the NPCs hear it in this frame as before
	IGame_Level* const hearing_level = g_pGameLevel;
	if (hearing_level)
		hearing_level->SoundEvent_Collect();
	if (::Sound)
		::Sound->update_results(true);
	if (hearing_level)
		hearing_level->SoundEvent_Collected();

	if (g_pGameLevel && g_pGameLevel->bReady)
	{
		PROF_EVENT("SoundEvent_Dispatch", PROF_CAT(Audio));
		g_pGameLevel->SoundEvent_Dispatch();
	}

	frame_log::mark(marks[stamps::game_scheduler]);
	if (!Device.Paused())
	{
		if (mt_Scheduler)
		{
			PROF_EVENT("Sheduler Deferred", PROF_CAT(GameLogic));
            if (mt_SchedulerRT)
            {
                ::Engine.Sheduler.Update();
            }
            else
            {
                ::Engine.Sheduler.UpdateDeferred();
                ::Engine.Sheduler.UpdateFinalize();
            }
		}
	}

	frame_log::mark(marks[stamps::game_parallel]);
	{
		PROF_EVENT("seqParallel", PROF_CAT(GameLogic));
		for (u32 pit = 0; pit < Device.seqParallel.size(); pit++)
		{
			// By value: the job may add others and move the list
			const auto job = Device.seqParallel[pit];
			if (!job.empty())
				job();
		}
		Device.seqParallel.clear();
	}

	// Physics contact callbacks in seqFrameMT can enter Lua. Do before GC
	frame_log::mark(marks[stamps::game_frame_mt]);
	{
		PROF_EVENT("seqFrameMT", PROF_CAT(GameLogic));
		Device.seqFrameMT.Process(rp_Frame);
	}
	frame_log::mark(marks[stamps::game_gc]);

	// ai_priority: only if the picture was done before this thread can fewer NPC updates make the frame shorter
	if (mt_Scheduler)
		::Engine.Sheduler.PriorityHeld(!Device.isRendering);

    // demonized: While Renderer prepares frame and GPU renders it, use time opportunity to repeatedly call Lua GC with small step value
    // Reduces stutters since less work will be done in main GC step or no work at all
    static auto LuaGC = []()
    {
        PROF_EVENT("seqLuaGC", PROF_CAT(Script));
        // Do at least once
        do
        {
            PROF_EVENT("LuaGC step", PROF_CAT(Script));
            Device.LuaGCCount++;
            if (Device.LuaGC() == 1) // 1 informs that GC cycle is complete
            {
                Device.LuaGCDone = true;
                break;
            }

        } while (Device.isRendering && Device.LuaGCCount < psLua_ParallelGC_CallAmount);
    };
    if (psLua_GCPace && Device.LuaGCPace)
    {
        // On this thread, after its last script call: see xrGame/lua_gc_pace.h
        PROF_EVENT("LuaGC pace", PROF_CAT(Script));
        Device.LuaGCPace(worked.GetElapsed_sec() * 1000000.f);
    }
    else if (psLua_ParallelGC && Device.LuaGC)
    {
        if (psLua_GCBudget > 0)
        {
            // On this thread, after its last script call, and for a limited time.
            // Same purpose as LUA_GCTIMEOUT in OpenXRay's LuaJIT, but automatic GC stays on
            PROF_EVENT("LuaGC budget", PROF_CAT(Script));
            CTimer timer;
            timer.Start();
            do
            {
                Device.LuaGCCount++;
                Device.LuaGCDone = Device.LuaGC() == 1;
            } while (!Device.LuaGCDone && timer.GetElapsed_sec() * 1000000.f < float(psLua_GCBudget));
        }
        else
            Device.secondary_tasks.run(LuaGC);
    }
	frame_log::mark(marks[stamps::game_end]);
}

int mt_game_thread = 0; // 1: GameThread has a thread of its own and does not wait for a free pool worker
int mt_best_cores_free = 4;
int mt_best_cores = -1; // -1: the engine decides, 0: Windows does, 1: main and game thread on the two best cores, the rest beside them, 2: all off the best mt_best_cores_free, 3: all on the better half
int mt_ccd = 0; // 1: main and game thread on different L3 caches (CCDs), 2: on the same one

namespace
{
job_thread* game_worker = nullptr; // never deleted, its thread may outlive the statics
bool game_worker_runs = false; // this frame's GameThread is on it
int placed = 0; // main thread: the mt_ccd value in force
std::atomic<u64> game_mask = {0};

// On the game thread, before each job
void place_game_thread()
{
	static u64 now = 0;
	const u64 wanted = game_mask.load(std::memory_order_relaxed);
	if (wanted == now)
		return;
	now = wanted;
	CPU::PlaceThread(wanted, "game");
}

void game_worker_entry(void* worker)
{
	static_cast<job_thread*>(worker)->loop(&place_game_thread);
}
}

void XRay::Engine::StartGameThread()
{
	game_worker_runs = mt_game_thread || mt_ccd || mt_best_cores == 1;
	if (!game_worker_runs)
	{
		Device.secondary_tasks.run(&GameThread);
		return;
	}
	if (!game_worker)
	{
		game_worker = xr_new<job_thread>();
		thread_spawn(game_worker_entry, "X-RAY Game thread", 0, game_worker);
	}
	game_worker->run(&GameThread);
}

void XRay::Engine::WaitGameThread()
{
	if (game_worker_runs)
		game_worker->wait();
	game_worker_runs = false;
}

void XRay::Engine::StopGameThread()
{
	if (game_worker)
		game_worker->stop();
	game_worker = nullptr;
}

void XRay::Engine::PlaceThreads()
{
	if (placed == mt_ccd + 16 * mt_best_cores + 256 * mt_best_cores_free)
		return;
	placed = mt_ccd + 16 * mt_best_cores + 256 * mt_best_cores_free;
	CPU::ThreadPair pair;
	u64 others = 0;
	const bool best = CPU::PlanBestCores(mt_best_cores < 0 && mt_ccd ? 0 : mt_best_cores, mt_best_cores_free, pair, others);
	if (mt_best_cores > 0 && !best)
		Msg("* mt_best_cores %d: Windows has no ranking of the cores, or there are too few", mt_best_cores);
	else if (mt_best_cores < 0 && !best)
		Msg("* mt_best_cores -1: the cores are left to Windows");
	if (!best)
		pair = CPU::PlanThreads(mt_ccd);
	static u64 others_mask = 0;
	if (others != others_mask)
		CPU::PlaceOthers(others);
	others_mask = others;
	if (best)
		Msg("* mt_best_cores %d: main 0x%016llX, game 0x%016llX, others 0x%016llX", mt_best_cores, pair.main, pair.game, others);
	else if (mt_ccd == 1 && !pair.separate)
		Msg("* mt_ccd 1: only one L3 cache to use, both threads stay together");
	else if (mt_ccd)
		Msg("* mt_ccd %d: %u L3 caches", mt_ccd, pair.domains);
	static u64 main_mask = 0;
	if (pair.main != main_mask)
		CPU::PlaceThread(pair.main, "main");
	main_mask = pair.main;
	game_mask = pair.game;
}
