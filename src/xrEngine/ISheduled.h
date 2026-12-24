#ifndef XRENGINE_ISHEDULED_H_INCLUDED
#define XRENGINE_ISHEDULED_H_INCLUDED

class ENGINE_API ISheduled
{
public:
	struct
	{
		u32 t_min : 14; // minimal bound of update time (sample: 20ms)
		u32 t_max : 14; // maximal bound of update time (sample: 200ms)
		u32 b_RT : 1;
		u32 b_locked : 1;
	} shedule;

	// ai_priority: sheduler_priority::tier. 0 for everything that is not a living NPC. Written on the main thread
	// before the scheduler's thread starts, or on that thread itself
	u8 shedule_tier = 0;
	bool shedule_kept = false; // sheduler_priority::importance::kept

#ifdef DEBUG
    u32 dbg_startframe;
    u32 dbg_update_shedule;
#endif

	ISheduled();
	virtual ~ISheduled();

	void shedule_register();
	void shedule_unregister();

	virtual float shedule_Scale() = 0;
	virtual void shedule_Update(u32 dt);
	// ai_sense_batch: called on a pool worker for every item due this frame, all joined before the first
	// shedule_Update of the batch. May only read shared state and write this object's own; no script calls
	virtual void shedule_Sense() {}
	virtual shared_str shedule_Name() const { return shared_str("unknown"); };
	virtual bool shedule_Needed() = 0;
};

#endif // #ifndef XRENGINE_ISHEDULED_H_INCLUDED
