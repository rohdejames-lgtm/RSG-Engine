#include "stdafx.h"
#pragma hdrstop

#include "SoundRender_Core.h"
#include "SoundRender_Emitter.h"
#include "SoundRender_Source.h"
#include "SoundRender_Front.h"

int psSoundMTUpdate = 0; // snd_mt_update

CSoundRender_Front::CSoundRender_Front(const ref_sound_data_ptr& owner) :
	owner_data(owner), emitter(nullptr), handed(false), b2D(FALSE), played_ms(0), sources_done(0)
{
}

ref_sound_data_ptr CSoundRender_Front::copy_data(const ref_sound_data& from)
{
	ref_sound_data_ptr data = xr_new<ref_sound_data>();
	data->handle = from.handle;
	data->s_type = from.s_type;
	data->g_type = from.g_type;
	// Only compared with 0 by the sound task. The real object is looked at when the event reaches the game
	data->g_object = (CObject*)size_t(1);
	data->fn_attached[0] = from.fn_attached[0];
	data->fn_attached[1] = from.fn_attached[1];
	data->dwBytesTotal = from.dwBytesTotal;
	data->fTimeTotal = from.fTimeTotal;
	return data;
}

void CSoundRender_Front::release()
{
	if (!owner_data)
		return;
	if (owner_data->feedback == this)
		owner_data->feedback = nullptr;
	owner_data = nullptr;
}

void CSoundRender_Front::post(ECommand type, float x, float y, float z)
{
	xrCriticalSectionGuard guard(&SoundRender->m_front_lock);
	if (!emitter)
		return;
	SCommand command;
	command.type = type;
	command.value.set(x, y, z);
	commands.push_back(command);
}

void CSoundRender_Front::execute(const SCommand& command)
{
	const Fvector& v = command.value;
	switch (command.type)
	{
	case cmd_2d: emitter->switch_to_2D(); break;
	case cmd_intro: emitter->switch_to_Intro(); break;
	case cmd_3d: emitter->switch_to_3D(); break;
	case cmd_position: emitter->set_position(v); break;
	case cmd_frequency: emitter->set_frequency(v.x); break;
	case cmd_range: emitter->set_range(v.x, v.y); break;
	case cmd_volume: emitter->set_volume(v.x); break;
	case cmd_priority: emitter->set_priority(v.x); break;
	case cmd_stop: emitter->m_stop_requested = true; break; // closes a file and calls OpenAL: left to the task
	case cmd_stop_deferred: emitter->stop(TRUE); break;
	case cmd_rewind: emitter->rewind(); break;
	case cmd_tail: execute_tail(tails[u32(v.x)]); break;
	}
}

void CSoundRender_Front::execute_tail(const STail& tail)
{
	ref_sound_data& data = *emitter->owner_data;
	data.fn_attached[data.fn_attached[0].size() ? 1 : 0] = tail.name;
	data.dwBytesTotal += tail.bytes;
	data.fTimeTotal += tail.seconds;
	emitter->fTimeToStop += tail.seconds;
}

// The sound task is not running
void CSoundRender_Front::execute_commands()
{
	for (const SCommand& command : commands)
		execute(command);
	commands.clear();
	tails.clear();
}

// The sound task is not running
void CSoundRender_Front::read_results()
{
	played_ms = emitter->play_time();
	if (!owner_data || !emitter->owner_data)
		return;
	for (; sources_done != emitter->m_sources_done; ++sources_done)
	{
		owner_data->fn_attached[0] = owner_data->fn_attached[1];
		owner_data->fn_attached[1] = "";
	}
	owner_data->handle = emitter->owner_data->handle;
}

void CSoundRender_Front::rewind()
{
	played_ms = 0;
	post(cmd_rewind);
}

void CSoundRender_Front::attach_tail(const shared_str& name, u32 bytes, float seconds)
{
	xrCriticalSectionGuard guard(&SoundRender->m_front_lock);
	if (!emitter)
		return;
	tails.push_back({name, bytes, seconds});
	post(cmd_tail, float(tails.size() - 1));
}

void CSoundRender_Front::switch_to_2D()
{
	b2D = TRUE;
	post(cmd_2d);
}

void CSoundRender_Front::switch_to_Intro()
{
	b2D = TRUE;
	post(cmd_intro);
}

void CSoundRender_Front::switch_to_3D()
{
	b2D = FALSE;
	post(cmd_3d);
}

void CSoundRender_Front::set_position(const Fvector& pos)
{
	if (owner_data && ((CSoundRender_Source*)owner_data->handle)->channels_num() == 1)
		params.update_position(pos);
	else
		params.position.set(0, 0, 0);
	post(cmd_position, pos.x, pos.y, pos.z);
}

void CSoundRender_Front::set_frequency(float freq)
{
	params.freq = freq;
	if (owner_data && owner_data->get_length_sec() < 10)
		params.freq *= (1.f + params.pitch_variation);
	post(cmd_frequency, freq);
}

void CSoundRender_Front::set_range(float min, float max)
{
	params.min_distance = min;
	params.max_distance = max;
	post(cmd_range, min, max);
}

void CSoundRender_Front::set_volume(float vol)
{
	params.volume = _valid(vol) ? vol : 0.f;
	post(cmd_volume, vol);
}

void CSoundRender_Front::set_priority(float p)
{
	post(cmd_priority, p);
}

void CSoundRender_Front::stop(BOOL bDeffered)
{
	xrCriticalSectionGuard guard(&SoundRender->m_front_lock);
	post(bDeffered ? cmd_stop_deferred : cmd_stop);
	if (!bDeffered)
		release();
}
