#ifndef SoundRender_FrontH
#define SoundRender_FrontH
#pragma once

#include "SoundRender.h"

// snd_mt_update: what the game holds as the feedback of a playing sound. The emitter behind it belongs to the
// sound task, so calls are written down here and carried out on the emitter while the task is not running.
class CSoundRender_Front : public CSound_emitter
{
	enum ECommand
	{
		cmd_2d,
		cmd_intro,
		cmd_3d,
		cmd_position,
		cmd_frequency,
		cmd_range,
		cmd_volume,
		cmd_priority,
		cmd_stop,
		cmd_stop_deferred,
		cmd_rewind,
		cmd_tail, // x = place in tails
	};

	struct SCommand
	{
		ECommand type;
		Fvector value;
	};

	struct STail
	{
		shared_str name;
		u32 bytes;
		float seconds;
	};

	xr_vector<SCommand> commands;
	xr_vector<STail> tails;

	void post(ECommand type, float x = 0.f, float y = 0.f, float z = 0.f);
	void execute(const SCommand& command);
	void execute_tail(const STail& tail);

public:
	ref_sound_data_ptr owner_data; // the game's data, empty after a stop
	CSoundRender_Emitter* emitter; // works on a copy of the data
	bool handed; // the sound task knows the emitter
	CSound_params params; // as the game set them
	BOOL b2D;
	u32 played_ms; // at the last finished update
	u32 sources_done; // tails the game's data was already told of

	CSoundRender_Front(const ref_sound_data_ptr& owner);

	static ref_sound_data_ptr copy_data(const ref_sound_data& from);
	void release(); // the game no longer has a playing sound
	void execute_commands();
	void read_results();

	void rewind();
	void attach_tail(const shared_str& name, u32 bytes, float seconds);

	BOOL is_2D() override { return b2D; }
	void switch_to_2D() override;
	void switch_to_Intro() override;
	void switch_to_3D() override;
	void set_position(const Fvector& pos) override;
	void set_frequency(float freq) override;
	void set_range(float min, float max) override;
	void set_volume(float vol) override;
	void set_priority(float p) override;
	void stop(BOOL bDeffered) override;
	const CSound_params* get_params() override { return &params; }
	u32 play_time() override { return played_ms; }
};

#endif
