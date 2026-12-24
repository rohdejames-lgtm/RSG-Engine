#include "stdafx.h"
#pragma hdrstop

#include "soundrender_TargetA.h"
#include "soundrender_emitter.h"
#include "soundrender_source.h"

xr_vector<u8> g_target_temp_data;
xr_vector<u8> g_target_temp_data_16;

CSoundRender_TargetA::CSoundRender_TargetA(): CSoundRender_Target()
{
	cache_gain = 0.f;
	cache_pitch = 1.f;
	pSource = 0;
	Slot = u32(-1);
	startup_buffers_queued = sdef_target_count;
	startup_audio_left = 0.f;
}

CSoundRender_TargetA::~CSoundRender_TargetA()
{
}

void CSoundRender_TargetA::SetSlot(ALuint NewSlot)
{
	Slot = NewSlot;
}

BOOL CSoundRender_TargetA::_initialize()
{
	inherited::_initialize();
	// initialize buffer
	A_CHK(alGenBuffers (sdef_target_count, pBuffers));
	alGenSources(1, &pSource);
	ALenum error = alGetError();
	if (AL_NO_ERROR == error)
	{
		A_CHK(alSourcei (pSource, AL_LOOPING, AL_FALSE));
		A_CHK(alSourcef (pSource, AL_MIN_GAIN, 0.f));
		A_CHK(alSourcef (pSource, AL_MAX_GAIN, 1.f));
		A_CHK(alSourcef (pSource, AL_GAIN, cache_gain));
		A_CHK(alSourcef (pSource, AL_PITCH, cache_pitch));
		return TRUE;
	}
	else
	{
		Msg("! sound: OpenAL: Can't create source. Error: %s.", (LPCSTR)alGetString(error));
		return FALSE;
	}
}

void CSoundRender_TargetA::_destroy()
{
	// clean up target
	if (alIsSource(pSource))
		alDeleteSources(1, &pSource);
	A_CHK(alDeleteBuffers (sdef_target_count, pBuffers));
	inherited::_destroy();
}

void CSoundRender_TargetA::_restart()
{
	_destroy();
	_initialize();
}

void CSoundRender_TargetA::start(CSoundRender_Emitter* E)
{
	inherited::start(E);

	// Calc storage
	buf_block = sdef_target_block * E->source()->m_wformat.nAvgBytesPerSec / 1000;
	g_target_temp_data.resize(buf_block);
	g_target_temp_data_16.resize(buf_block * 2);
}

void CSoundRender_TargetA::render()
{
	attach_opened();
	if (psSoundDecodeBudget > 0)
		queue_initial_buffer();
	else
	{
		startup_buffers_queued = sdef_target_count;
		for (u32 buf_idx = 0; buf_idx < sdef_target_count; buf_idx++)
			fill_block(pBuffers[buf_idx]);

		A_CHK(alSourceQueueBuffers(pSource, sdef_target_count, pBuffers));
	}
	if (Slot != u32(-1) && !m_pEmitter->bIntro)
	{
		A_CHK(alSource3i(pSource, AL_AUXILIARY_SEND_FILTER, Slot, 0, AL_FILTER_NULL));
	}
	// demonized: explicitly disable effects by sending sounds to null slot, ie. not sending
	else
	{
		A_CHK(alSource3i(pSource, AL_AUXILIARY_SEND_FILTER, AL_EFFECTSLOT_NULL, 0, NULL));
	}
	A_CHK(alSourcePlay(pSource));
	if (startup_buffers_queued >= sdef_target_count && m_pEmitter->m_ahead)
	{
		m_pEmitter->m_ahead->release_lines();
		m_pEmitter->m_ahead.reset();
	}

	inherited::render();
}

void CSoundRender_TargetA::stop()
{
	if (rendering)
	{
		A_CHK(alSourceStop(pSource));
		A_CHK(alSourcei (pSource, AL_BUFFER, NULL));
		A_CHK(alSourcei (pSource, AL_SOURCE_RELATIVE, TRUE));
	}
	startup_buffers_queued = sdef_target_count;
	inherited::stop();
}

void CSoundRender_TargetA::rewind()
{
	inherited::rewind();

	A_CHK(alSourceStop(pSource));
	A_CHK(alSourcei (pSource, AL_BUFFER, NULL));
	if (psSoundDecodeBudget > 0)
		queue_initial_buffer();
	else
	{
		startup_buffers_queued = sdef_target_count;
		for (u32 buf_idx = 0; buf_idx < sdef_target_count; buf_idx++)
			fill_block(pBuffers[buf_idx]);
		A_CHK(alSourceQueueBuffers (pSource, sdef_target_count, pBuffers));
	}
	A_CHK(alSourcePlay (pSource));
}

void CSoundRender_TargetA::update()
{
	inherited::update();

	if (startup_buffers_queued < sdef_target_count)
		prime_buffer();

	ALint processed;
	// Get status
	A_CHK(alGetSourcei(pSource, AL_BUFFERS_PROCESSED, &processed));

	if (processed > 0)
	{
		while (processed)
		{
			ALuint BufferID;
			A_CHK(alSourceUnqueueBuffers(pSource, 1, &BufferID));
			fill_block(BufferID);
			A_CHK(alSourceQueueBuffers(pSource, 1, &BufferID));
			--processed;
		}

		ALint state;
		A_CHK(alGetSourcei(pSource, AL_SOURCE_STATE, &state));
		if (state == AL_STOPPED)
		A_CHK(alSourcePlay(pSource));
	}
	else
	{
		// processed == 0
		// check play status -- if stopped then queue is not being filled fast enough
		ALint state;
		A_CHK(alGetSourcei(pSource, AL_SOURCE_STATE, &state));
		if (state != AL_PLAYING)
		{
			//			Log		("Queuing underrun detected.");
			A_CHK(alSourcePlay(pSource));
		}
	}
}

void CSoundRender_TargetA::fill_parameters()
{
	CSoundRender_Emitter* SE = m_pEmitter;
	VERIFY(SE);

	inherited::fill_parameters();

	// 3D params
	VERIFY2(m_pEmitter, SE->source()->file_name());
	A_CHK(alSourcef (pSource, AL_REFERENCE_DISTANCE, m_pEmitter->p_source.min_distance));

	VERIFY2(m_pEmitter, SE->source()->file_name());
	A_CHK(alSourcef (pSource, AL_MAX_DISTANCE, m_pEmitter->p_source.max_distance));

	VERIFY2(m_pEmitter, SE->source()->file_name ());
	A_CHK(alSource3f(pSource, AL_POSITION, m_pEmitter->p_source.position.x,m_pEmitter->p_source.position.y,-m_pEmitter->
		p_source.position.z));

	VERIFY2(m_pEmitter, SE->source()->file_name());
	A_CHK(alSource3f(pSource, AL_VELOCITY, m_pEmitter->p_source.velocity.x, m_pEmitter->p_source.velocity.y, -m_pEmitter->p_source.velocity.z));

	VERIFY2(m_pEmitter, SE->source()->file_name());
	A_CHK(alSourcei (pSource, AL_SOURCE_RELATIVE, m_pEmitter->b2D));

	A_CHK(alSourcef (pSource, AL_ROLLOFF_FACTOR, psSoundRolloff));

	VERIFY2(m_pEmitter, SE->source()->file_name());
	float _gain = m_pEmitter->smooth_volume;
	clamp(_gain, EPS_S, 1.f);
	if (!fsimilar(_gain, cache_gain, 0.01f))
	{
		cache_gain = _gain;
		A_CHK(alSourcef (pSource, AL_GAIN, _gain));
	}

	VERIFY2(m_pEmitter, SE->source()->file_name());
	float _pitch = m_pEmitter->p_source.freq;
	clamp(_pitch, EPS_L, 2.f);

	if (!fsimilar(cache_pitch, _pitch * psSpeedOfSound))
	{
		cache_pitch = _pitch * psSpeedOfSound;

		// Only update time to stop for non-looped sounds
		if (!m_pEmitter->iPaused && (m_pEmitter->m_current_state == CSoundRender_Emitter::stStarting || m_pEmitter->m_current_state == CSoundRender_Emitter::stPlaying || m_pEmitter->m_current_state == CSoundRender_Emitter::stSimulating))
			m_pEmitter->fTimeToStop = SoundRender->fTimer_Value + ((m_pEmitter->get_length_sec() - (SoundRender->fTimer_Value - m_pEmitter->fTimeStarted)) / cache_pitch);

		A_CHK(alSourcef(pSource, AL_PITCH, cache_pitch));
	}
	VERIFY2(m_pEmitter, SE->source()->file_name());
}

void CSoundRender_TargetA::fill_block(ALuint BufferID)
{
	R_ASSERT(m_pEmitter);
	ALuint format = (m_pEmitter->source()->m_wformat.nChannels == 1) ? AL_FORMAT_MONO16 : AL_FORMAT_STEREO16;
	if (format == AL_FORMAT_MONO16)
	{
		m_pEmitter->fill_block(&g_target_temp_data.front(), g_target_temp_data.size());
		A_CHK(alBufferData(BufferID, format, &g_target_temp_data.front(), g_target_temp_data.size(), m_pEmitter->source()->m_wformat.nSamplesPerSec));
	}
	else
	{
		m_pEmitter->fill_block(&g_target_temp_data_16.front(), g_target_temp_data_16.size());
		A_CHK(alBufferData(BufferID, format, &g_target_temp_data_16.front(), g_target_temp_data_16.size(), m_pEmitter->source()->m_wformat.nSamplesPerSec));
	}
}

// From NextRay (SoundRender_TargetA.cpp), same idea in Quark: a start decodes one block here
// and update() queues the others. Unlike NextRay the first block is a whole one, not 150 ms.
void CSoundRender_TargetA::queue_initial_buffer()
{
	fill_block(pBuffers[0], buf_block);
	A_CHK(alSourceQueueBuffers(pSource, 1, pBuffers));
	startup_buffers_queued = 1;
	startup_audio_left = float(sdef_target_block) / 1000.f;
}

void CSoundRender_TargetA::prime_buffer()
{
	// blocks refilled by update() are not counted, so the estimate can only be too low
	startup_audio_left -= SoundRender->fTimer_Delta * cache_pitch;
	// not from NextRay: a target close to running dry is filled whatever the budget says
	const bool running_dry = startup_audio_left < .25f || psSoundDecodeBudget <= 0;
	if (!running_dry && !SoundRender->try_begin_target_prime())
		return;

	const u64 prime_started = CPU::QPC();
	const ALuint buffer = pBuffers[startup_buffers_queued];
	fill_block(buffer, buf_block);
	A_CHK(alSourceQueueBuffers(pSource, 1, &buffer));
	++startup_buffers_queued;
	startup_audio_left += float(sdef_target_block) / 1000.f;
	SoundRender->finish_target_prime(CPU::QPC() - prime_started);
}

// a block of this target's own size; the shared scratch only grows here
void CSoundRender_TargetA::fill_block(ALuint BufferID, ALuint block_size)
{
	R_ASSERT(m_pEmitter);
	const bool mono = m_pEmitter->source()->m_wformat.nChannels == 1;
	xr_vector<u8>& storage = mono ? g_target_temp_data : g_target_temp_data_16;
	if (storage.size() < block_size)
		storage.resize(block_size);
	m_pEmitter->fill_block(&storage.front(), block_size);
	A_CHK(alBufferData(BufferID, mono ? AL_FORMAT_MONO16 : AL_FORMAT_STEREO16, &storage.front(), block_size, m_pEmitter->source()->m_wformat.nSamplesPerSec));
}

void CSoundRender_TargetA::source_changed()
{
	dettach();
	attach();
}
