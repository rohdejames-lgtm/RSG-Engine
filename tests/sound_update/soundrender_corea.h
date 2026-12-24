// Stands for the OpenAL core: listener and counters only
#pragma once
#include "soundrender_core.h"
#include <AL/al.h>
#include <AL/efx.h>
#define A_CHK(x) x
class CSoundRender_CoreA : public CSoundRender_Core
{
	Fvector position{};
public:
	ALuint slot = 0;
	void _initialize(int stage) override;
	void _clear() override;
	void set_master_volume(float) override {}
	void default_device_changed() override {}
	const Fvector& listener_position() override { return m_async ? m_front_listener : position; }
	const Fvector& listener_now() override { return position; }
	void update_listener(const Fvector& P, const Fvector&, const Fvector&, float) override { position = P; }
	void set_listener(const CSoundRender_Environment&) override {}
	void get_listener(CSoundRender_Environment&) override {}
	void commit() override {}
	// for the test
	void finish() { while (m_task_state == task_queued || m_task_state == task_running) std::this_thread::yield(); }
	size_t playing() { return s_emitters.size() + s_front.size(); }
};
