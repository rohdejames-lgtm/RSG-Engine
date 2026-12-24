#pragma once

#include "ISheduled.h"
#include "xrShedulerPolicy.h"
#include "xrShedulerPriority.h"

class ENGINE_API CSheduler
{
private:
	struct Item
	{
		shared_str scheduled_name;
		u32 dwTimeForExecute;
		u32 dwTimeOfLastExecute;
		ISheduled* Object;
		sheduler_policy::cost_history cost;
		bool delayed = false; // ai_priority has put this update off

		IC bool operator <(Item& I)
		{
			return dwTimeForExecute > I.dwTimeForExecute;
		}
	};

	struct ItemReg
	{
		BOOL OP;
		BOOL RT;
		ISheduled* Object;
	};

private:
	xr_vector<Item> ItemsRT;
	xr_vector<Item> Items;
	xr_vector<ItemReg> Registration;

	xrSRWLock ItemsLock;

	volatile ISheduled* m_current_step_obj;

	bool m_processing_now;
	bool m_processing_nowRT;

	IC void PushImpl(Item& I);
	IC void PushImpl(Item&& I);
	IC void Push(Item& I);
	IC void Push(Item&& I);
	IC void Pop();
	IC void PopImpl();
	IC Item& Top()
	{
		return Items.front();
	}

	void internal_Register(ISheduled* A, BOOL RT = FALSE);
	bool internal_Unregister(ISheduled* A, BOOL RT, bool warn_on_not_found = true);
	void internal_Registration();

	// ai_priority
	bool PriorityActive() const;
	bool FlushActive() const;
	void FlushLimit();
	u32 m_flush_since = 0; // game time at which level.scheduler_flush(true) was first seen, 0 - it is off
	void PriorityFrame();
	void PriorityStep();
	void PriorityCount(const Item& T, u32 waited, u32 cost_us);
	u64 m_priority_frame_start = 0;
	u32 m_priority_frame_time = 0; // game time of the previous scheduler pass
	float m_priority_frame_length = 16.f; // game time of one frame, ms, average
	u64 m_priority_think_us = 0; // NPC updates of this frame
	bool m_priority_held = true;
	bool m_priority_behind = false;
	float m_priority_need = 0.f; // see sheduler_priority::plan
public:
	// ai_priority: state and counters, see xrShedulerPriority.h
	sheduler_priority::overload priority;
	sheduler_priority::counters priority_counters;
	sheduler_priority::counters priority_period; // the same since the last line of ai_counters
	// The game thread at its end: is the main thread already waiting for it?
	void PriorityHeld(bool held) { m_priority_held = held; }
	u64 cycles_start;
	u64 cycles_limit;
	volatile bool m_bTerminating;
public:
	void ProcessStep();
	void Process();

	void UpdateInit();
	void UpdateRT();
	void UpdateDeferred();
	void UpdateFinalize();
	void Update();

#ifdef DEBUG
    bool Registered(ISheduled* object) const;
#endif // DEBUG
	void Register(ISheduled* A, BOOL RT = FALSE);
	void Unregister(ISheduled* A);
	void EnsureOrder(ISheduled* Before, ISheduled* After);

	void Initialize();
	void Destroy();
};
