#include "stdafx.h"
#pragma hdrstop

#include "cl_intersect.h"
#include "SoundRender_Core.h"
#include "SoundRender_Emitter.h"
#include "SoundRender_Front.h"
#include "SoundRender_TargetA.h"
#include "SoundRender_Source.h"
#include "SoundRender_CoreA.h"

CSoundRender_Emitter* CSoundRender_Core::i_play(ref_sound* S, BOOL _loop, float delay)
{
	PROF_EVENT("CSoundRender_Core::i_play", PROF_CAT(Audio));
	VERIFY(S->_p->feedback==0);
	if (m_async)
	{
		xrCriticalSectionGuard guard(&m_front_lock);
		CSoundRender_Front* front = xr_new<CSoundRender_Front>(S->_p);
		ref_sound copy;
		copy._p = CSoundRender_Front::copy_data(*S->_p);
		front->emitter = xr_new<CSoundRender_Emitter>();
		front->emitter->front = front;
		copy._p->feedback = front->emitter;
		front->emitter->start(&copy, _loop, delay);
		front->params = front->emitter->p_source;
		S->_p->feedback = front;
		s_front.push_back(front);
		return front->emitter;
	}
	CSoundRender_Emitter* E = xr_new<CSoundRender_Emitter>();
	S->_p->feedback = E;
	E->start(S, _loop, delay);
	s_emitters.push_back(E);
	return E;
}

void CSoundRender_Core::update(const Fvector& P, const Fvector& D, const Fvector& N)
{
	PROF_EVENT("CSoundRender_Core::update", PROF_CAT(Audio));
	if (0 == bReady) return;

	if (m_async != !!psSoundMTUpdate)
		set_async(!!psSoundMTUpdate);
	if (m_async)
	{
		update_async(P, D, N);
		return;
	}

	check_devices();
	bLocked = TRUE;
	update_sounds(P, D, N);
	update_events();
	bLocked = FALSE;
}

void CSoundRender_Core::check_devices()
{
	if (bPendingDeviceListRefresh)
	{
		bPendingDeviceListRefresh = FALSE;
		refresh_devices();
	}
	if (bPendingDefaultDeviceSwitch)
	{
		bPendingDefaultDeviceSwitch = FALSE;
		default_device_changed();
	}
}

void CSoundRender_Core::update_sounds(const Fvector& P, const Fvector& D, const Fvector& N)
{
	u32 it;
	float new_tm = Timer.GetElapsed_sec();
	fTimer_Delta = new_tm - fTimer_Value;
	//.	float dt					= float(Timer_Delta)/1000.f;
	float dt_sec = fTimer_Delta;
	fTimer_Value = new_tm;

	// snd_occlusion_budget, from NextRay: 64..128 rays and 2 ms per update
	m_occlusion_queries = 0;
	m_occlusion_query_time_ticks = 0;
	m_occlusion_query_budget = _min(128u, _max(64u, (u32(s_targets.size()) + 1u) / 2u));
	m_occlusion_query_time_budget_ticks = CPU::qpc_freq * 2000ull / 1000000ull;

	s_emitters_u ++;

	// Firstly update emitters, which are now being rendered
	//Msg	("! update: r-emitters");
	for (it = 0; it < s_targets.size(); it++)
	{
		CSoundRender_Target* T = s_targets[it];
		CSoundRender_Emitter* E = T->get_emitter();
		if (E)
		{
			E->update(dt_sec);
			E->marker = s_emitters_u;
			E = T->get_emitter(); // update can stop itself
			if (E) T->priority = E->priority();
			else T->priority = -1;
		}
		else
		{
			T->priority = -1;
		}
	}

	// Update emmitters
	//Msg	("! update: emitters");
	for (it = 0; it < s_emitters.size(); it++)
	{
		CSoundRender_Emitter* pEmitter = s_emitters[it];
		if (pEmitter->marker != s_emitters_u)
		{
			pEmitter->update(dt_sec);
			pEmitter->marker = s_emitters_u;
		}
		if (!pEmitter->isPlaying())
		{
			// Stopped
			if (pEmitter->front)
				s_finished.push_back(pEmitter->front);
			xr_delete(pEmitter);
			s_emitters.erase(s_emitters.begin() + it);
			it--;
		}
	}

	PROF_TAG("sound emitters", s_emitters.size());

	// Get currently rendering emitters
	//Msg	("! update: targets");
	s_targets_defer.clear();
	s_targets_pu ++;
	// snd_decode_budget, from NextRay
	m_target_buffers_primed = 0;
	m_target_prime_time_ticks = 0;
	m_target_prime_time_budget_ticks = CPU::qpc_freq * u64(_max(psSoundDecodeBudget, 0)) / 1000ull;
	// u32 PU				= s_targets_pu%s_targets.size();
	// snd_batch_updates: every value set on a playing source, on the listener or on the effect made OpenAL build and
	// hand over a whole block of settings, six to eight blocks for each playing sound in every update. From here to
	// the listener below OpenAL only notes the values and hands them over together, one block for each sound. All
	// values are still sent every time, so nothing can be out of date after a new device or a reused source. Sounds
	// that start in this update start after that, as before.
	const bool batch = psSoundBatchUpdates && updates_defer();
	for (it = 0; it < s_targets.size(); it++)
	{
		CSoundRender_Target* T = s_targets[it];
		if (T->get_emitter())
		{
			// Has emmitter, maybe just not started rendering
			if (T->get_Rendering())
			{
				/*if	(PU == it)*/
				T->fill_parameters();
				T->update();
			}
			else
				s_targets_defer.push_back(T);
		}
	}

	// Commit parameters from pending targets
	if (!s_targets_defer.empty())
	{
		//Msg	("! update: start render - commit");
		s_targets_defer.erase(std::unique(s_targets_defer.begin(), s_targets_defer.end()), s_targets_defer.end());
		for (it = 0; it < s_targets_defer.size(); it++)
			s_targets_defer[it]->fill_parameters();
	}

	// update EFX
	if (m_is_supported)
	{
		if (bListenerMoved)
		{
			bListenerMoved = FALSE;
			e_target_ptr = get_environment(P);
			if (!e_target_ptr)
				e_target_ptr = &e_identity;
		}

		// demonized: Interpolate from e_current to 95% of e_target in close to exact time
		constexpr float percent = 0.95f;
		float alpha = 1.0f - std::exp(std::log(1.0f - percent) * dt_sec / snd_efx_environment_change_time);
		clamp(alpha, 0.f, 1.f);
		//Msg("interpolating from e_current to e_target %.2f", std::min(e_current.Reverb, e_target_ptr->Reverb) / std::max(e_current.Reverb, e_target_ptr->Reverb));
		e_current.lerp(e_current, *e_target_ptr, alpha);

		set_listener(e_current);
		commit();
	}

	// update listener
	update_listener(P, D, N, dt_sec);
	if (batch)
		updates_process();

	// Start rendering of pending targets
	if (!s_targets_defer.empty())
	{
		CSoundRender_CoreA* Core = (CSoundRender_CoreA*)this;
		//Msg	("! update: start render");
		for (it = 0; it < s_targets_defer.size(); it++)
		{
			CSoundRender_TargetA* Ptr = (CSoundRender_TargetA*)s_targets_defer[it];
			if (m_is_supported)
				Ptr->SetSlot(Core->slot);
			Ptr->render();
		}
	}
}

static u32 g_saved_event_count = 0;

// snd_mt_update. Everything below runs on the thread that called update() before, except run_task()

void CSoundRender_Core::run_task()
{
	u32 expected = task_queued;
	if (!m_task_state.compare_exchange_strong(expected, task_running, std::memory_order_acquire))
		return;
	PROF_EVENT("Sound: update task", PROF_CAT(Audio));
	for (CSoundRender_Emitter* emitter : s_emitters)
	{
		if (!emitter->m_stop_requested)
			continue;
		emitter->m_stop_requested = false;
		emitter->i_stop();
	}
	update_sounds(m_task_P, m_task_D, m_task_N);
	m_task_state.store(task_done, std::memory_order_release);
}

void CSoundRender_Core::update_async(const Fvector& P, const Fvector& D, const Fvector& N)
{
	xrCriticalSectionGuard guard(&m_front_lock);
	// Queued a frame ago and no worker was free: done here, as without the switch
	run_task();
	// Still at work: the calls of the game stay written down until the next frame
	if (m_task_state.load(std::memory_order_acquire) == task_running)
		return;

	read_results();
	send_front_events();
	check_devices();
	execute_commands();

	u32 ahead = 0;
	for (CSoundRender_Front* front : s_front)
	{
		if (front->handed)
			continue;
		front->handed = true;
		s_emitters.push_back(front->emitter);
		if (ahead < 8)
		{
			front->emitter->prepare_ahead(m_ahead_tasks);
			ahead += front->emitter->m_ahead ? 1 : 0;
		}
	}

	m_task_P = P;
	m_task_D = D;
	m_task_N = N;
	m_task_state.store(task_queued, std::memory_order_release);
	m_task.run([this]() { run_task(); });
}

void CSoundRender_Core::update_results(bool events)
{
	if (!m_async)
		return;
	xrCriticalSectionGuard guard(&m_front_lock);
	read_results();
	if (events)
		send_front_events();
}

void CSoundRender_Core::read_results()
{
	if (m_task_state.load(std::memory_order_acquire) != task_done)
		return;
	m_task_state.store(task_idle, std::memory_order_relaxed);

	m_front_listener = listener_now();
	for (const event& E : s_events)
	{
		const CSoundRender_Emitter* emitter = (CSoundRender_Emitter*)E.first->feedback;
		if (!emitter || !emitter->front)
			continue;
		// Stopped by the game, or the object is gone, since the task saw it
		const ref_sound_data_ptr& data = emitter->front->owner_data;
		if (data && data->g_object && data->g_type)
			s_front_events.push_back(mk_pair(data, E.second));
	}
	s_events.clear_not_free();

	for (CSoundRender_Front* front : s_finished)
	{
		front->release();
		front->emitter = nullptr;
	}
	s_finished.clear_not_free();

	u32 kept = 0;
	for (u32 it = 0; it < s_front.size(); it++)
	{
		CSoundRender_Front* front = s_front[it];
		if (!front->emitter)
		{
			xr_delete(front);
			continue;
		}
		if (front->handed)
			front->read_results();
		s_front[kept++] = front;
	}
	s_front.resize(kept);

	m_front_stats._rendered = 0;
	for (CSoundRender_Target* T : s_targets)
		if (T->get_emitter() && T->get_Rendering()) m_front_stats._rendered++;
	m_front_stats._simulated = s_emitters.size();
	m_front_stats._cache_hits = cache._stat_hit;
	m_front_stats._cache_misses = cache._stat_miss;
	m_front_stats._cache_misses_all = u32(cache.all_misses());
	m_front_stats._cache_lines_used = cache.lines_used();
	m_front_stats._cache_lines = cache.lines_total();
	cache.stats_clear();
}

void CSoundRender_Core::send_front_events()
{
	if (Handler)
	{
		PROF_EVENT("CSoundRender_Core::update_events", PROF_CAT(Audio));
		g_saved_event_count = s_front_events.size();
		for (u32 it = 0; it < s_front_events.size(); it++)
			Handler(s_front_events[it].first, s_front_events[it].second);
	}
	s_front_events.clear_not_free();
}

void CSoundRender_Core::execute_commands()
{
	for (CSoundRender_Front* front : s_front)
		if (front->emitter)
			front->execute_commands();
}

void CSoundRender_Core::settle()
{
	if (!m_async)
		return;
	xrCriticalSectionGuard guard(&m_front_lock);
	run_task();
	m_task.wait();
	m_ahead_tasks.wait();
	read_results();
	execute_commands();
	for (CSoundRender_Front* front : s_front)
	{
		if (!front->handed)
		{
			front->handed = true;
			s_emitters.push_back(front->emitter);
		}
		if (front->emitter->m_stop_requested)
		{
			front->emitter->m_stop_requested = false;
			front->emitter->i_stop();
		}
	}
}

void CSoundRender_Core::set_async(bool on)
{
	if (on == m_async)
		return;
	xrCriticalSectionGuard guard(&m_front_lock);
	if (on)
	{
		m_task_random.seed(::Random.randI());
		m_front_listener = listener_now();
		ZeroMemory(&m_front_stats, sizeof(m_front_stats));
		for (CSoundRender_Emitter* emitter : s_emitters)
		{
			if (!emitter->owner_data)
				continue;
			CSoundRender_Front* front = xr_new<CSoundRender_Front>(emitter->owner_data);
			front->emitter = emitter;
			front->handed = true;
			front->params = emitter->p_source;
			front->b2D = emitter->b2D;
			front->sources_done = emitter->m_sources_done;
			front->played_ms = emitter->play_time();
			front->owner_data->feedback = front;
			emitter->owner_data = CSoundRender_Front::copy_data(*front->owner_data);
			emitter->owner_data->feedback = emitter;
			emitter->front = front;
			s_front.push_back(front);
		}
		m_async = true;
		return;
	}

	settle();
	send_front_events();
	for (CSoundRender_Front* front : s_front)
	{
		CSoundRender_Emitter* emitter = front->emitter;
		emitter->front = nullptr;
		if (emitter->owner_data)
		{
			emitter->owner_data->feedback = nullptr;
			emitter->owner_data = front->owner_data;
			emitter->owner_data->feedback = emitter;
		}
		front->owner_data = nullptr;
		xr_delete(front);
	}
	s_front.clear();
	m_async = false;
}

void CSoundRender_Core::update_events()
{
	PROF_EVENT("CSoundRender_Core::update_events", PROF_CAT(Audio));
	g_saved_event_count = s_events.size();
	for (u32 it = 0; it < s_events.size(); it++)
	{
		event& E = s_events[it];
		Handler(E.first, E.second);
	}
	s_events.clear_not_free();
}

void CSoundRender_Core::statistic(CSound_stats* dest, CSound_stats_ext* ext)
{
	if (m_async)
	{
		// Called while drawing: the numbers of the last finished update
		xrCriticalSectionGuard guard(&m_front_lock);
		if (dest)
		{
			*dest = m_front_stats;
			dest->_events = g_saved_event_count;
		}
		for (u32 it = 0; ext && it < s_front.size(); it++)
		{
			CSoundRender_Front* front = s_front[it];
			if (!front->owner_data)
				continue;
			CSound_stats_ext::SItem _I;
			_I._3D = !front->b2D;
			_I._rendered = front->played_ms != 0;
			_I.params = front->params;
			_I.volume = front->params.volume;
			_I.name = front->owner_data->handle->file_name();
			_I.game_object = front->owner_data->g_object;
			_I.game_type = front->owner_data->g_type;
			_I.type = front->owner_data->s_type;
			ext->append(_I);
		}
		return;
	}
	if (dest)
	{
		dest->_rendered = 0;
		for (u32 it = 0; it < s_targets.size(); it++)
		{
			CSoundRender_Target* T = s_targets[it];
			if (T->get_emitter() && T->get_Rendering()) dest->_rendered++;
		}
		dest->_simulated = s_emitters.size();
		dest->_cache_hits = cache._stat_hit;
		dest->_cache_misses = cache._stat_miss;
		dest->_cache_misses_all = u32(cache.all_misses());
		dest->_cache_lines_used = cache.lines_used();
		dest->_cache_lines = cache.lines_total();
		dest->_events = g_saved_event_count;
		cache.stats_clear();
	}
	if (ext)
	{
		for (u32 it = 0; it < s_emitters.size(); it++)
		{
			CSoundRender_Emitter* _E = s_emitters[it];
			CSound_stats_ext::SItem _I;
			_I._3D = !_E->b2D;
			_I._rendered = !!_E->target;
			_I.params = _E->p_source;
			_I.volume = _E->smooth_volume;
			if (_E->owner_data)
			{
				_I.name = _E->source()->fname;
				_I.game_object = _E->owner_data->g_object;
				_I.game_type = _E->owner_data->g_type;
				_I.type = _E->owner_data->s_type;
			}
			else
			{
				_I.game_object = 0;
				_I.game_type = 0;
				_I.type = st_Effect;
			}
			ext->append(_I);
		}
	}
}


#ifndef _EDITOR
static float occlusion_ray(CDB::COLLIDER& DB, const CDB::MODEL* som, const Fvector& hear_pt, const Fvector& point)
{
	float occ_value = 1.f;
	Fvector dir;
	dir.sub(point, hear_pt);
	float range = dir.magnitude();
	dir.div(range);

	DB.ray_options(CDB::OPT_CULL);
	DB.ray_query(som, hear_pt, dir, range);
	u32 r_cnt = DB.r_count();
	if (0 != r_cnt)
	{
		CDB::RESULT* _B = DB.r_begin();
		for (u32 k = 0; k < r_cnt; k++)
		{
			CDB::RESULT* R = _B + k;
			occ_value *= *(float*)&R->dummy;
		}
	}
	return occ_value;
}
#endif

float CSoundRender_Core::get_occlusion_ray(const Fvector& hear_pt, const Fvector& point)
{
#ifndef _EDITOR
	if (0 != geom_SOM)
	{
		thread_local CDB::COLLIDER collider;
		return occlusion_ray(collider, geom_SOM, hear_pt, point);
	}
#endif
	return 1.f;
}

float CSoundRender_Core::get_occlusion_to(const Fvector& hear_pt, const Fvector& snd_pt, float dispersion)
{
	PROF_EVENT("CSoundRender_Core::get_occlusion_to", PROF_CAT(Audio));
	float occ_value = 1.f;

	if (0 != geom_SOM)
	{
		// Calculate RAY params
		Fvector pos;
		pos.random_dir();
		pos.mul(dispersion);
		pos.add(snd_pt);

#ifdef _EDITOR
		Fvector dir;
		dir.sub(pos, hear_pt);
		float range = dir.magnitude();
		dir.div(range);
		ETOOLS::ray_options		(CDB::OPT_CULL);
		ETOOLS::ray_query		(geom_SOM,hear_pt,dir,range);
		u32 r_cnt				= ETOOLS::r_count();
		CDB::RESULT*	_B 		= ETOOLS::r_begin();
		for (u32 k = 0; k < r_cnt; k++)
			occ_value *= *(float*)&_B[k].dummy;
#else
		occ_value = occlusion_ray(geom_DB_game, geom_SOM, hear_pt, pos);
#endif
	}
	return occ_value;
}

float CSoundRender_Core::get_occlusion(Fvector& P, float R, Fvector* occ)
{
	PROF_EVENT("CSoundRender_Core::get_occlusion", PROF_CAT(Audio));
	float occ_value = 1.f;

	// Calculate RAY params
	Fvector base = listener_now();
	Fvector pos, dir;
	float range;
	pos.random_dir(random());
	pos.mul(R);
	pos.add(P);
	dir.sub(pos, base);
	range = dir.magnitude();
	dir.div(range);

	if (0 != geom_MODEL)
	{
		bool bNeedFullTest = true;
		// 1. Check cached polygon
		float _u, _v, _range;
		if (CDB::TestRayTri(base, dir, occ, _u, _v, _range, true))
			if (_range > 0 && _range < range)
			{
				occ_value = psSoundOcclusionScale;
				bNeedFullTest = false;
			}
		// 2. Polygon doesn't picked up - real database query
		if (bNeedFullTest)
		{
#ifdef _EDITOR
			ETOOLS::ray_options		(CDB::OPT_ONLYNEAREST);
			ETOOLS::ray_query		(geom_MODEL,base,dir,range);
			if (0!=ETOOLS::r_count()){ 
				// cache polygon
				const CDB::RESULT*	R = ETOOLS::r_begin			();
#else
			// NextRay: any hit means occluded, so the first one is enough
			geom_DB.ray_options(psSoundOcclusionBudget ? CDB::OPT_ONLYFIRST : CDB::OPT_ONLYNEAREST);
			geom_DB.ray_query(geom_MODEL, base, dir, range);
			if (0 != geom_DB.r_count())
			{
				// cache polygon
				const CDB::RESULT* R = geom_DB.r_begin();
#endif
				const CDB::TRI& T = geom_MODEL->get_tris()[R->id];
				const Fvector* V = geom_MODEL->get_verts();
				occ[0].set(V[T.verts[0]]);
				occ[1].set(V[T.verts[1]]);
				occ[2].set(V[T.verts[2]]);
				occ_value = psSoundOcclusionScale;
			}
		}
	}
	if (0 != geom_SOM)
	{
#ifdef _EDITOR
		ETOOLS::ray_options		(CDB::OPT_CULL);
		ETOOLS::ray_query		(geom_SOM,base,dir,range);
		u32 r_cnt				= ETOOLS::r_count();
        CDB::RESULT*	_B 		= ETOOLS::r_begin();
#else
		geom_DB.ray_options(CDB::OPT_CULL);
		geom_DB.ray_query(geom_SOM, base, dir, range);
		u32 r_cnt = geom_DB.r_count();
		CDB::RESULT* _B = geom_DB.r_begin();
#endif
		if (0 != r_cnt)
		{
			for (u32 k = 0; k < r_cnt; k++)
			{
				CDB::RESULT* R = _B + k;
				occ_value *= *(float*)&R->dummy;
			}
		}
	}
	return occ_value;
}
