#include "stdafx.h"
#include "xrSheduler.h"
#include "xr_object.h"
#include "IGame_Level.h"

#include "../xrCore/profiler.h"
#include "../xrCore/_thread_types.h"
#include "xrShedulerAhead.h"

float psShedulerCurrent = 10.f;
float psShedulerTarget = 10.f;
const float psShedulerReaction = 0.1f;

// Limits of the adaptive budget, ms. 66 ms lets the scheduler alone hold a frame at 15 fps
float psShedulerTargetMin = 3.f;
float psShedulerTargetMax = 66.f;

// Hard-budget mode: fixed budget, checked before every item, with cost prediction. See xrShedulerPolicy.h
BOOL SchedulerBudgetMode = FALSE;
float SchedulerBudgetMs = 6.f;
int SchedulerHeavyUs = 1750;
int SchedulerMaxHeavy = 3;

// ai_priority: under real overload NPCs think in order of importance. See xrShedulerPriority.h
BOOL SchedulerPriority = TRUE;
float SchedulerPriorityTargetMs = 0.f; // frame time above which it acts, 0 - automatic
// ai_priority_think_share: the least share of the target frame time NPC thinking gets under overload. 1 - always the
// whole target, as before. See sheduler_priority::think_ceiling_ms
float SchedulerPriorityThinkShare = 1.f;

//-------------------------------------------------------------------------------------
void CSheduler::Initialize()
{
	m_current_step_obj = NULL;
	m_processing_now = false;
	m_processing_nowRT = false;
	m_bTerminating = false;
}

void CSheduler::Destroy()
{
	m_bTerminating = true;
	internal_Registration();

	{
		xrSRWLockGuard g(ItemsLock);
		for (u32 it = 0; it < Items.size(); it++)
		{
			if (0 == Items[it].Object)
			{
				Items.erase(Items.begin() + it);
				it--;
			}
		}
	}
	
#ifdef DEBUG
    if (!Items.empty())
    {
        string1024 _objects;
        _objects[0] = 0;

        Msg("! Sheduler work-list is not empty");
        for (u32 it = 0; it < Items.size(); it++)
            Msg("%s", Items[it].Object->shedule_Name().c_str());
    }
#endif // DEBUG

	ItemsRT.clear();

	{
		xrSRWLockGuard g(ItemsLock);
		Items.clear();
	}
	
	Registration.clear();
}

void CSheduler::internal_Registration()
{
	xr_unordered_flat_map<ISheduled*, u32> final_states;
	final_states.reserve(Registration.size());

	// Get latest state of sheduled object
	for (u32 it = 0; it < Registration.size(); it++)
	{
		ItemReg& R = Registration[it];
		final_states[R.Object] = it;
	}

	// In the order of registration: the order of the map depends on the addresses of the objects, so those that came
	// in one frame got their first turns in another order each time
	for (u32 it = 0; it < Registration.size(); it++)
	{
		ItemReg& R = Registration[it];
		if (final_states[R.Object] != it)
			continue;
		if (R.OP)
			internal_Register(R.Object, R.RT);
		else
			internal_Unregister(R.Object, R.RT);
	}

	Registration.clear();
}

void CSheduler::internal_Register(ISheduled* O, BOOL RT)
{
	VERIFY(!O->shedule.b_locked);
	if (RT)
	{
		// Fill item structure
		Item TNext;
		TNext.dwTimeForExecute = Device.dwTimeGlobal;
		TNext.dwTimeOfLastExecute = Device.dwTimeGlobal;
		TNext.Object = O;
		TNext.scheduled_name = O->shedule_Name();
		O->shedule.b_RT = TRUE;

		ItemsRT.push_back(std::move(TNext));
	}
	else
	{
		// Fill item structure
		Item TNext;
		TNext.dwTimeForExecute = Device.dwTimeGlobal;
		TNext.dwTimeOfLastExecute = Device.dwTimeGlobal;
		TNext.Object = O;
		TNext.scheduled_name = O->shedule_Name();
		O->shedule.b_RT = FALSE;

		// Insert into priority Queue
		Push(std::move(TNext));
	}
}

bool CSheduler::internal_Unregister(ISheduled* O, BOOL RT, bool warn_on_not_found)
{
	//the object may be already dead
	//VERIFY (!O->shedule.b_locked) ;
	if (RT)
	{
		for (u32 i = 0; i < ItemsRT.size(); i++)
		{
			if (ItemsRT[i].Object == O)
			{
				ItemsRT.erase(ItemsRT.begin() + i);
				return (true);
			}
		}
	}
	else
	{
		if (m_current_step_obj == O)
		{
			m_current_step_obj = NULL;
			return true;
		}

		xrSRWLockGuard g(ItemsLock);
		for (u32 i = 0; i < Items.size(); i++)
		{
			if (Items[i].Object == O)
			{
				Items[i].Object = NULL;
				return (true);
			}
		}
	}

#ifdef DEBUG
    if (warn_on_not_found)
        Msg("! scheduled object %s tries to unregister but is not registered", *O->shedule_Name());
#endif // DEBUG

	return (false);
}

#ifdef DEBUG
bool CSheduler::Registered(ISheduled* object) const
{
    u32 count = 0;
    typedef xr_vector<Item> ITEMS;

    {
        ITEMS::const_iterator I = ItemsRT.begin();
        ITEMS::const_iterator E = ItemsRT.end();
        for (; I != E; ++I)
            if ((*I).Object == object)
            {
                // Msg ("0x%8x found in RT",object);
                count = 1;
                break;
            }
    }
    {
        ITEMS::const_iterator I = Items.begin();
        ITEMS::const_iterator E = Items.end();
        for (; I != E; ++I)
            if ((*I).Object == object)
            {
                // Msg ("0x%8x found in non-RT",object);
                VERIFY(!count);
                count = 1;
                break;
            }
    }

    {
        ITEMS::const_iterator I = ItemsProcessed.begin();
        ITEMS::const_iterator E = ItemsProcessed.end();
        for (; I != E; ++I)
            if ((*I).Object == object)
            {
                // Msg ("0x%8x found in process items",object);
                VERIFY(!count);
                count = 1;
                break;
            }
    }

    typedef xr_vector<ItemReg> ITEMS_REG;
    ITEMS_REG::const_iterator I = Registration.begin();
    ITEMS_REG::const_iterator E = Registration.end();
    for (; I != E; ++I)
    {
        if ((*I).Object == object)
        {
            if ((*I).OP)
            {
                // Msg ("0x%8x found in registration on register",object);
                VERIFY(!count);
                ++count;
            }
            else
            {
                // Msg ("0x%8x found in registration on UNregister",object);
                VERIFY(count == 1);
                --count;
            }
        }
    }

    if (!count && (m_current_step_obj == object))
    {
        VERIFY2(m_processing_now, "trying to unregister self unregistering object while not processing now");
        count = 1;
    }
    VERIFY(!count || (count == 1));
    return (count == 1);
}
#endif // DEBUG

void CSheduler::Register(ISheduled* A, BOOL RT)
{
#ifdef DEBUG
	VERIFY(!Registered(A));
#endif
	ItemReg R;
	R.OP = TRUE;
	R.RT = RT;
	R.Object = A;
	R.Object->shedule.b_RT = RT;

	Registration.push_back(std::move(R));
}

void CSheduler::Unregister(ISheduled* A)
{
#ifdef DEBUG
	VERIFY(Registered(A));
#endif

	// wait until done with m_current_step_obj
	if (m_current_step_obj == A)
	{
		// Loop until the worker releases the object
        xrSpinWait w;
		while (m_current_step_obj == A)
		{
            w();
		}
	}

	if (!( (!A->shedule.b_RT && m_processing_now) || (A->shedule.b_RT && m_processing_nowRT) ))
	{
		if (internal_Unregister(A, A->shedule.b_RT, false))
			return;
	}

	ItemReg R;
	R.OP = FALSE;
	R.RT = A->shedule.b_RT;
	R.Object = A;

	Registration.push_back(std::move(R));
}

void CSheduler::EnsureOrder(ISheduled* Before, ISheduled* After)
{
	VERIFY(Before->shedule.b_RT && After->shedule.b_RT);

	for (u32 i = 0; i < ItemsRT.size(); i++)
	{
		if (ItemsRT[i].Object == After)
		{
			Item A = ItemsRT[i];
			ItemsRT.erase(ItemsRT.begin() + i);
			ItemsRT.push_back(std::move(A));
			return;
		}
	}
}

void CSheduler::PushImpl(Item& I)
{
	Items.push_back(I);
	std::push_heap(Items.begin(), Items.end());
}

void CSheduler::PushImpl(Item&& I)
{
	Items.push_back(std::move(I));
	std::push_heap(Items.begin(), Items.end());
}

void CSheduler::Push(Item& I)
{
	xrSRWLockGuard g(ItemsLock);
	PushImpl(I);
}

void CSheduler::Push(Item&& I)
{
	xrSRWLockGuard g(ItemsLock);
	PushImpl(std::move(I));
}

void CSheduler::PopImpl()
{
	std::pop_heap(Items.begin(), Items.end());
	Items.pop_back();
}

void CSheduler::Pop()
{
	xrSRWLockGuard g(ItemsLock);
	PopImpl();
}

int SchedulerBatchSize = 256;
// ai_think_ahead (first name: ai_sense_batch): the parallel phase of all items due this frame on the worker pool,
// before their updates. See xrShedulerAhead.h
BOOL SchedulerSenseBatch = FALSE;
// Lanes of that phase, 0 - by the processor: 2 to 8. Only tests set it
int SchedulerAheadLanes = 0;

template <class Body>
static void think_ahead(size_t count, Body&& body)
{
	const unsigned lanes = SchedulerAheadLanes > 0
		? sheduler_ahead::lanes(unsigned(SchedulerAheadLanes), count)
		: sheduler_ahead::lanes(CPU::pool_threads, count);
	sheduler_ahead::run(count, lanes, [](unsigned lane_count, const auto& lane)
	{
		xr_parallel_for(unsigned(0), lane_count, lane);
	}, body);
}
BOOL SchedulerLog = FALSE;
extern ENGINE_API IGame_Level* g_pGameLevel;

static u32 ticks_to_us(u64 ticks)
{
	return u32(_min<u64>(ticks * 1000000ull / CPU::qpc_freq, u32(-1)));
}

static float priority_target()
{
	return SchedulerPriorityTargetMs > 0.f ? SchedulerPriorityTargetMs : sheduler_priority::automatic_target_ms;
}

bool CSheduler::FlushActive() const
{
	return g_pGameLevel && g_pGameLevel->schedulerFlush;
}

// level.scheduler_flush(true) switches off the batch limit and ai_priority while a level starts. The script that takes it
// back does so by a time event, 8 s after the loading screen. If that event never comes (an error in another one can stop
// the whole queue), every frame of the level updated everybody who was due. So it ends by itself
static const u32 flush_longest_ms = 20000;

void CSheduler::FlushLimit()
{
	if (!FlushActive() || Device.dwPrecacheFrame)
	{
		m_flush_since = 0;
		return;
	}
	if (!m_flush_since)
		m_flush_since = _max(Device.dwTimeGlobal, u32(1));
	else if (Device.dwTimeGlobal - m_flush_since > flush_longest_ms)
	{
		g_pGameLevel->schedulerFlush = false;
		m_flush_since = 0;
		Msg("! scheduler_flush was still on after %u s and is switched off: no script has taken it back", flush_longest_ms / 1000);
	}
}

bool CSheduler::PriorityActive() const
{
	return SchedulerPriority && priority.level > 0.f && Device.dwPrecacheFrame == 0
		&& !FlushActive();
}

// Before the pass: what the last frame cost
void CSheduler::PriorityFrame()
{
	const u64 now = CPU::QPC();
	const float length_ms = float(ticks_to_us(now - m_priority_frame_start)) / 1000.f;
	const u32 length_game = Device.dwTimeGlobal - m_priority_frame_time;
	const bool first = !m_priority_frame_start;
	const float think_ms = float(m_priority_think_us) / 1000.f;
	const bool held = m_priority_held;
	const bool behind = m_priority_behind;

	m_priority_frame_start = now;
	m_priority_frame_time = Device.dwTimeGlobal;
	m_priority_think_us = 0;
	const float need = m_priority_need;
	m_priority_behind = false;
	m_priority_need = 0.f;
	++priority_period.passes;
	m_priority_held = true; // unless the game thread says otherwise at its end

	if (!SchedulerPriority || Device.dwPrecacheFrame)
	{
		priority.reset_averages();
		return;
	}
	// No previous frame to speak of: the first one, or the game was paused or loading in between
	if (first || length_ms > 1000.f)
		return;

	m_priority_frame_length += (float(_min(length_game, u32(100))) - m_priority_frame_length) * 0.1f;
	priority.frame(length_ms, think_ms, held, behind, priority_target(), need);
}

void CSheduler::PriorityCount(const Item& T, u32 waited, u32 cost_us)
{
	const u8 tier = T.Object->shedule_tier;
	m_priority_think_us += cost_us;
	for (auto* c : {&priority_counters, &priority_period})
	{
		++c->updates[tier];
		if (T.delayed)
			++c->delayed[tier];
		c->longest_wait[tier] = _max(c->longest_wait[tier], waited);
	}
}

// The pass under overload, instead of ProcessStep. Everything that is not an NPC runs when it is due. NPCs run by
// deadline, and only as many as it takes to meet all deadlines; the others keep their due time and are asked again in
// the next frame
void CSheduler::PriorityStep()
{
	const u32 dwTime = Device.dwTimeGlobal;
	static xr_vector<Item> Batch;
	static xr_vector<sheduler_priority::request> Requests;
	static xr_vector<u8> Run;
	Batch.clear();
	Requests.clear();

	{
		xrSRWLockGuard g(ItemsLock);
		while (!Items.empty() && Top().dwTimeForExecute < dwTime)
		{
			Item& T = Top();
			if (T.Object && T.Object->shedule_Needed())
				Batch.push_back(std::move(T));
			PopImpl();
		}
	}
	if (Batch.empty())
		return;

	Run.assign(Batch.size(), 1);
	const bool share_rule = SchedulerPriorityThinkShare < 1.f;
	const u32 frame_time = u32(iCeil(m_priority_frame_length));
	++priority_period.acted;
	// With hard_wait_ms the background cannot give way any further after the first round, so the important must not either
	const float squeeze = share_rule ? _min(priority.squeeze, sheduler_priority::squeeze_first_round) : priority.squeeze;
	for (size_t it = 0; it < Batch.size(); ++it)
	{
		const Item& T = Batch[it];
		const auto tier = sheduler_priority::tier(T.Object->shedule_tier);
		if (tier == sheduler_priority::tier_none)
			continue;
		const u32 interval = T.dwTimeForExecute - T.dwTimeOfLastExecute;
		// A newcomer has not waited for anything yet
		u32 wait = interval ? sheduler_priority::squeezed_limit(tier, T.Object->shedule_kept, interval, priority.level, squeeze) : 0;
		if (share_rule) // everybody runs after hard_wait_ms anyway: due a little earlier, so that they do not all come at once
			wait = _min(wait, sheduler_priority::hard_wait_ms - 50);
		Requests.push_back({it, T.dwTimeOfLastExecute + wait, T.cost.predicted_us(), tier, false,
			share_rule && interval ? T.dwTimeOfLastExecute + sheduler_priority::hard_wait_ms : u32(-1)});
	}
	if (!Requests.empty())
		m_priority_behind = sheduler_priority::plan(&Requests.front(), &Requests.front() + Requests.size(), dwTime,
			frame_time, u32(sheduler_priority::think_ceiling_ms(priority_target(),
				priority.rest_ms, SchedulerPriorityThinkShare) * 1000.f), &m_priority_need);
	for (const auto& R : Requests)
	{
		Run[R.index] = R.run;
		if (R.run && R.deadline <= dwTime + frame_time)
			++priority_period.forced[R.level];
	}

	// ai_sense_batch, only for those who will use it. See ProcessStep for the rules
	if (SchedulerSenseBatch && !m_bTerminating)
	{
		PROF_EVENT("Sheduler sense batch", PROF_CAT(AI));
		think_ahead(Batch.size(), [](size_t item)
		{
			if (Run[item])
				Batch[item].Object->shedule_Sense();
		});
	}

	// In the order of the plan; what is not an NPC first, by due time as always
	static xr_vector<size_t> Order;
	Order.clear();
	for (size_t it = 0; it < Batch.size(); ++it)
		if (Batch[it].Object->shedule_tier == sheduler_priority::tier_none)
			Order.push_back(it);
	for (const auto& R : Requests)
		Order.push_back(R.index);

	for (const size_t index : Order)
	{
		Item& T = Batch[index];
		if (!Run[index])
		{
			T.delayed = true;
			continue;
		}
		if (m_bTerminating)
			break;

		m_current_step_obj = T.Object;

		// The same as in ProcessStep
		const u32 Elapsed = dwTime - T.dwTimeOfLastExecute;
		u32 dwMin = _max(u32(30), T.Object->shedule.t_min);
		u32 dwMax = (1000 + T.Object->shedule.t_max) / 2;
		float scale = T.Object->shedule_Scale();
		u32 dwUpdate = dwMin + iFloor(float(dwMax - dwMin) * scale);
		clamp(dwUpdate, u32(_max(dwMin, u32(20))), dwMax);

		const u64 update_start = CPU::QPC();
		T.Object->shedule_Update(clampr(Elapsed, u32(1), u32(_max(u32(T.Object->shedule.t_max), u32(1000)))));
		const u32 cost_us = ticks_to_us(CPU::QPC() - update_start);
		T.cost.add(cost_us);
		if (T.Object->shedule_tier)
			PriorityCount(T, Elapsed, cost_us);

		T.dwTimeForExecute = dwTime + dwUpdate;
		T.dwTimeOfLastExecute = dwTime;
		T.scheduled_name = T.Object->shedule_Name();
		T.delayed = false;
		m_current_step_obj = NULL;
	}

	xrSRWLockGuard g(ItemsLock);
	for (auto& T : Batch)
		PushImpl(std::move(T));
	// The adaptive target of the normal pass stays as it was: it goes on from there when the load is gone
}

void CSheduler::ProcessStep()
{
	if (PriorityActive())
	{
		PriorityStep();
		return;
	}

	// Normal priority
	u32 dwTime = Device.dwTimeGlobal;
	static xr_vector<Item> ItemsBatch;
	ItemsBatch.clear();
	u32 ItemsCount = Items.size();
	float target = psShedulerTarget;

    u32 batchSize = FlushActive() ? 65536 : SchedulerBatchSize;

	{
		xrSRWLockGuard g(ItemsLock);
		while (!Items.empty() && Top().dwTimeForExecute < dwTime && ItemsBatch.size() < batchSize)
		{
			// Optional: Also stop collecting if we are already out of time
			// (Prevents grabbing items we won't even touch)
			if (Device.dwPrecacheFrame == 0 && CPU::QPC() > cycles_limit)
				break;

			// Add item to batch
			Item& T = Top();
			if (T.Object && T.Object->shedule_Needed())
			{
				ItemsBatch.push_back(std::move(T));
			}	
			PopImpl();
		}
	}

	if (ItemsBatch.empty())
	{
		// always try to decrease target
		psShedulerTarget -= psShedulerReaction;
		return;
	}

	// Joined here, before the first update: nothing is unregistered, destroyed or scripted in between, and no lock
	// is held. An item whose update is then skipped or cut off keeps what it sensed for its next update
	if (SchedulerSenseBatch && !m_bTerminating)
	{
		PROF_EVENT("Sheduler sense batch", PROF_CAT(AI));
		think_ahead(ItemsBatch.size(), [](size_t item)
		{
			if (ISheduled* object = ItemsBatch[item].Object)
				object->shedule_Sense();
		});
	}

	static xr_vector<Item> ItemsProcessed;
	ItemsProcessed.clear();
	int i = 0;

	// The first frames of a level load are not budgeted, same as in the adaptive mode
	const bool hard_budget = SchedulerBudgetMode && Device.dwPrecacheFrame == 0;
	sheduler_policy::frame_budget budget{
		u32(SchedulerBudgetMs * 1000.f), u32(SchedulerHeavyUs), u32(SchedulerMaxHeavy)
	};
	static xr_vector<Item> ItemsSkipped;
	ItemsSkipped.clear();
	u32 max_late = 0;
	const auto to_us = ticks_to_us;

	{
		for (i = 0; i < ItemsBatch.size(); ++i)
		{
			// Stop if about to exit
			if (m_bTerminating)
				break;

			// Stop if really underestimated the cost of batch, check every 8th item
			if (!hard_budget && (i % 8) == 0 && Device.dwPrecacheFrame == 0 && CPU::QPC() > cycles_limit)
			{
				psShedulerTarget += (psShedulerReaction * 3);
				break;
			}

			Item& T = ItemsBatch[i];
			if (!T.Object)
				continue;

			if (hard_budget)
			{
				const auto decision = budget.ask(to_us(CPU::QPC() - cycles_start), T.cost);
				if (decision == sheduler_policy::decision::stop)
					break;
				if (decision == sheduler_policy::decision::skip)
				{
					// Keeps its due time, so it is ahead of everything newer next frame
					ItemsSkipped.push_back(std::move(T));
					continue;
				}
				max_late = _max(max_late, dwTime - T.dwTimeForExecute);
			}

			m_current_step_obj = T.Object;

			// Update
			u32 Elapsed = dwTime - T.dwTimeOfLastExecute;

			// Calc next update interval
			u32 dwMin = _max(u32(30), T.Object->shedule.t_min);
			u32 dwMax = (1000 + T.Object->shedule.t_max) / 2;
			float scale = T.Object->shedule_Scale();
			u32 dwUpdate = dwMin + iFloor(float(dwMax - dwMin) * scale);
			clamp(dwUpdate, u32(_max(dwMin, u32(20))), dwMax);

			// ai_priority only watches here: who runs, when and in which order is not its business without overload
			const bool watched = SchedulerPriority && T.Object->shedule_tier;
			const u64 update_start = hard_budget || watched ? CPU::QPC() : 0;
			T.Object->shedule_Update(clampr(Elapsed, u32(1), u32(_max(u32(T.Object->shedule.t_max), u32(1000)))));
			if (hard_budget || watched)
			{
				const u32 cost_us = to_us(CPU::QPC() - update_start);
				T.cost.add(cost_us);
				if (hard_budget)
					budget.finished(cost_us);
				if (watched && T.Object->shedule_tier)
					PriorityCount(T, Elapsed, cost_us);
			}

			// Fill item structure
			Item TNext;
			TNext.dwTimeForExecute = dwTime + dwUpdate;
			TNext.dwTimeOfLastExecute = dwTime;
			TNext.Object = T.Object;
			TNext.scheduled_name = T.Object->shedule_Name();
			TNext.cost = T.cost;
			ItemsProcessed.push_back(std::move(TNext));

			m_current_step_obj = NULL;
		}
	}

	if (SchedulerLog)
		Msg("Sheduler: cycles_start[%llu] cycles_limit[%llu] qpc_freq[%llu] Target[%f] psShedulerReaction[%f] NewTarget[%f] ItemsCount[%d] ItemsBatch[%d], ItemsActuallyProcessed [%d]",
			cycles_start,
			cycles_limit,
			CPU::qpc_freq,
			target,
			psShedulerReaction,
			psShedulerTarget,
			ItemsCount,
			ItemsBatch.size(),
			i);

	if (SchedulerLog && hard_budget)
		Msg("Sheduler budget: limit[%u us] spent[%u us] due[%u] run[%u] heavy[%u] skipped[%u] left[%u] max_late[%u ms]",
			budget.budget_us,
			to_us(CPU::QPC() - cycles_start),
			ItemsBatch.size(),
			budget.started,
			budget.heavy_started,
			ItemsSkipped.size(),
			ItemsBatch.size() - i,
			max_late);

	// From here on a skipped item is just another one to put back
	for (auto& T : ItemsSkipped)
		ItemsProcessed.push_back(std::move(T));
	
	// Reinsertion
	{
		// Strategy
		// Rule of thumb: if k < n / log2(n), push_heap is faster. With default batch size of 128 its always faster, start choosing only with 256
		// Otherwise, dump and heapify
		// For n=3000, log2(n) is ~11.5. n/11.5 is ~260.
		// We use a simple approximation: n >> 4 (which is n / 16) for a conservative safety margin.
		u32 k = ItemsProcessed.size() + (ItemsBatch.size() - i);
		u32 n = Items.size();

		xrSRWLockGuard g(ItemsLock);

		if (k < 256 || k < (n >> 4))
		{
			// Push finished
			for (auto& T : ItemsProcessed)
			{
				if (T.Object)
					PushImpl(std::move(T));
			}

			// Push unprocessed
			for (int j = i; j < ItemsBatch.size(); ++j)
			{
				if (ItemsBatch[j].Object)
					PushImpl(std::move(ItemsBatch[j]));
			}
		}
		else
		{
			// Push finished
			for (auto& T : ItemsProcessed)
			{
				if (T.Object)
					Items.push_back(std::move(T));
			}

			// Push unprocessed
			for (int j = i; j < ItemsBatch.size(); ++j)
			{
				if (ItemsBatch[j].Object)
					Items.push_back(std::move(ItemsBatch[j]));
			}

			// Heapify
			std::make_heap(Items.begin(), Items.end());
		}
		ItemsProcessed.clear();
	}
	
	// always try to decrease target
	psShedulerTarget -= psShedulerReaction;
}

void CSheduler::UpdateInit()
{
	PROF_EVENT(PROF_CAT(GameLogic));
	R_ASSERT(Device.Statistic);
	// Initialize
	Device.Statistic->Sheduler.Begin();
	internal_Registration();
}

void CSheduler::UpdateRT()
{
	PROF_EVENT(PROF_CAT(GameLogic));

	// Realtime priority
	m_processing_nowRT = true;
	u32 dwTime = Device.dwTimeGlobal;
	for (u32 it = 0; it < ItemsRT.size(); it++)
	{
		Item& T = ItemsRT[it];
		R_ASSERT(T.Object);
		if (!T.Object->shedule_Needed())
		{
			T.dwTimeOfLastExecute = dwTime;
			continue;
		}

		u32 Elapsed = dwTime - T.dwTimeOfLastExecute;
#ifdef DEBUG
		VERIFY(T.Object->dbg_startframe != Device.dwFrame);
		T.Object->dbg_startframe = Device.dwFrame;
#endif
		T.Object->shedule_Update(Elapsed);
		T.dwTimeOfLastExecute = dwTime;
	}
	m_processing_nowRT = false;
}

void CSheduler::UpdateDeferred()
{
	PROF_EVENT(PROF_CAT(GameLogic));

	cycles_start = CPU::QPC();
	FlushLimit();
	PriorityFrame();
	if (SchedulerBudgetMode)
		psShedulerCurrent = psShedulerTarget = SchedulerBudgetMs;
	cycles_limit = CPU::qpc_freq * u64(iCeil(psShedulerCurrent)) / 1000ull + cycles_start;

	// Normal (sheduled)
	m_processing_now = true;
	ProcessStep();
	m_processing_now = false;
}

void CSheduler::UpdateFinalize()
{
	PROF_EVENT(PROF_CAT(GameLogic));

	clamp(psShedulerTarget, psShedulerTargetMin, _max(psShedulerTargetMin, psShedulerTargetMax));
	psShedulerCurrent = 0.9f * psShedulerCurrent + 0.1f * psShedulerTarget;
	Device.Statistic->fShedulerLoad = psShedulerCurrent;

	// Finalize
	internal_Registration();
	Device.Statistic->Sheduler.End();
}

void CSheduler::Update()
{
	PROF_EVENT(PROF_CAT(GameLogic));

	UpdateInit();
	UpdateRT();
	UpdateDeferred();
	UpdateFinalize();
}
