////////////////////////////////////////////////////////////////////////////
//	Module 		: stalker_animation_manager_update.cpp
//	Created 	: 25.02.2003
//  Modified 	: 13.12.2006
//	Author		: Dmitriy Iassenev
//	Description : Stalker animation manager update cycle
////////////////////////////////////////////////////////////////////////////

#include "pch_script.h"
#include "stalker_animation_manager.h"
#include "ai/stalker/ai_stalker.h"
#include "game_object_space.h"
#include "script_callback_ex.h"
#include "profiler.h"
#include "stalker_movement_manager_smart_cover.h"
#include "Inventory.h"
#include "weapon.h"
#include "missile.h"
#include "object_handler_planner.h"
#include "stalker_animation_data.h"

void CStalkerAnimationManager::play_delayed_callbacks()
{
	take_ended_script_animation();

	if (m_call_script_callback)
	{
		m_call_script_callback = false;
		object().callback(GameObject::eScriptAnimation)();
		return;
	}

	if (m_call_global_callback)
	{
		m_call_global_callback = false;
		if (m_global_callback)
			m_global_callback();
		return;
	}
}

IC bool CStalkerAnimationManager::script_callback() const
{
	if (script_animations().empty())
		return (false);

	return (object().callback(GameObject::eScriptAnimation));
}

IC bool CStalkerAnimationManager::need_update() const
{
	if (script_callback())
		return (true);

	return (non_script_need_update());
}

IC void CStalkerAnimationManager::update_tracks()
{
	// Else the renderer moves the blends. Whom it does not draw keeps the first step of the blend into his walk, and with it
	// the first tenth of the speed (play_legs), as long as nobody looks
	if (!need_update() && !(object().walks_unseen() && object().Visual()->getVisData().hom_frame + 2 <= Device.dwFrame))
		return;

	m_skeleton_animated->UpdateTracks();
}

#ifdef USE_HEAD_BONE_PART_FAKE
IC void CStalkerAnimationManager::play_script_impl()
{
	clear_unsafe_callbacks();
	global().reset();
	torso().reset();
	legs().reset();

	const CStalkerAnimationScript& selected = assign_script_animation();
	script().animation(selected.animation());
	if (selected.use_movement_controller())
	{
		script().target_matrix(selected.transform(object()));
		if (m_start_new_script_animation)
		{
			m_start_new_script_animation = false;
			if (selected.has_transform() && object().animation_movement())
				object().destroy_anim_mov_ctrl();
		}
	}

	script().play(
		m_skeleton_animated,
		script_play_callback,
		selected.use_movement_controller(),
		selected.local_animation(),
		false,
		m_script_bone_part_mask
	);

	// Nothing plays, so nothing would end: take it out of the queue, or the NPC waits for it for ever
	if (!script().blend())
		m_script_animation_ended.store(true, std::memory_order_release);

	head().animation(assign_head_animation());
	head().play(m_skeleton_animated, head_play_callback, false, false);
}
#else // USE_HEAD_BONE_PART_FAKE
IC	void CStalkerAnimationManager::play_script_impl			()
{
    clear_unsafe_callbacks	();
    global().reset			();
    head().reset			();
    torso().reset			();
    legs().reset			();

    const CStalkerAnimationScript	&selected = assign_script_animation();
    script().animation		(selected.animation());
    script().play			(
        m_skeleton_animated,
        script_play_callback,
        selected.use_movement_controller(),
        selected.local_animation(),
        false,
        m_script_bone_part_mask
        );
}
#endif // USE_HEAD_BONE_PART_FAKE

bool CStalkerAnimationManager::play_script()
{
	if (script_animations().empty())
	{
		m_start_new_script_animation = false;
		script().reset();
		return (false);
	}

	play_script_impl();

	return (true);
}

#ifdef USE_HEAD_BONE_PART_FAKE
IC void CStalkerAnimationManager::play_global_impl(const MotionID& animation, bool const& animation_movement_controller)
{
	torso().reset();
	legs().reset();

	global().animation(animation);
	global().play(
		m_skeleton_animated,
		global_play_callback,
		animation_movement_controller,
		true,
		false,
		m_script_bone_part_mask,
		true
	);

	if (m_global_modifier)
		m_global_modifier(global().blend());

	head().animation(assign_head_animation());
	head().play(m_skeleton_animated, head_play_callback, false, false);

	// Nothing plays, so nothing would end: go on as global_play_callback does
	if (!global().blend())
	{
		global().on_animation_end();
		if (m_global_callback)
			m_call_global_callback = true;
	}
}
#else // USE_HEAD_BONE_PART_FAKE
IC	void CStalkerAnimationManager::play_global_impl			(const MotionID &animation, bool const &animation_movement_controller)
{
    head().reset			();
    torso().reset			();
    legs().reset			();

    global().animation		(animation);
    global().play			(m_skeleton_animated,global_play_callback,false,false,false);
}
#endif // USE_HEAD_BONE_PART_FAKE

bool CStalkerAnimationManager::play_global()
{
	bool animation_movement_controller = false;
	const MotionID& global_animation = assign_global_animation(animation_movement_controller);
	if (!global_animation)
	{
		clear_unsafe_callbacks();
		global().reset();
		return (false);
	}

	play_global_impl(global_animation, animation_movement_controller);

	return (true);
}

IC void CStalkerAnimationManager::play_head()
{
	head().animation(assign_head_animation());
	head().play(m_skeleton_animated, head_play_callback, false, false);
}

IC void CStalkerAnimationManager::play_torso()
{
	torso().animation(assign_torso_animation());
	torso().play(m_skeleton_animated, torso_play_callback, false, false);
}

void CStalkerAnimationManager::play_legs()
{
	float speed = 0.f;
	bool first_time = !legs().animation();
	bool result = legs().animation(assign_legs_animation());

	if (!first_time && !result && legs().blend())
	{
		float amount = legs().blend()->blendAmount;
		m_previous_speed = (m_target_speed - m_previous_speed) * amount + m_previous_speed;
	}

	legs().play(m_skeleton_animated, legs_play_callback, false, false, !fis_zero(m_target_speed));

	if (result && legs().blend())
	{
		float amount = legs().blend()->blendAmount;
		speed = (m_target_speed - m_previous_speed) * amount + m_previous_speed;
	}

	if (fis_zero(speed))
		return;

	if (!legs().blend())
		return;

	object().movement().setup_speed_from_animation(speed);
}

void CStalkerAnimationManager::update_impl()
{
	m_update_step = "alive";
	if (!object().g_Alive())
		return;

	m_update_step = "tracks";
	update_tracks();
	m_update_step = "callbacks";
	play_delayed_callbacks();
#ifdef HOLDERCUSTOM_NEW
	if (object().Holder())
		return;
#endif

	m_update_step = "script";
	if (play_script())
		return;

	m_update_step = "global";
	if (play_global())
		return;

	m_update_step = "head";
	play_head();
	m_update_step = "torso";
	play_torso();
	m_update_step = "legs";
	play_legs();

	m_update_step = "synchronize";
	torso().synchronize(m_skeleton_animated, m_legs);
}

// Runs before the stack is unwound, so the calls that led to the fault are still there. Takes no lock and no memory
static int note_fault(const EXCEPTION_POINTERS* info, u32& code, u64& address, u64& access, u64* frames, u32& count,
                      u32 max_count)
{
	const EXCEPTION_RECORD& record = *info->ExceptionRecord;
	code = record.ExceptionCode;
	address = u64(record.ExceptionAddress);
	access = code == EXCEPTION_ACCESS_VIOLATION && record.NumberParameters > 1 ? record.ExceptionInformation[1] : 0;
	count = 0;
	if (code == EXCEPTION_STACK_OVERFLOW)
		return EXCEPTION_EXECUTE_HANDLER;

	__try
	{
		CONTEXT c = *info->ContextRecord;
		while (c.Rip && count < max_count)
		{
			frames[count++] = c.Rip;
			DWORD64 base, establisher;
			void* data;
			RUNTIME_FUNCTION* f = RtlLookupFunctionEntry(c.Rip, &base, nullptr);
			if (!f)
				break;
			RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, f, &c, &data, &establisher, nullptr);
		}
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
	}
	return EXCEPTION_EXECUTE_HANDLER;
}

// As catch (...) in this engine: gets access violations as well as thrown exceptions, and no destructor runs on the
// way here. What update_impl holds or has begun when it fails stays so
bool CStalkerAnimationManager::update_caught(update_fault& fault)
{
	__try
	{
		update_impl();
		return true;
	}
	__except (note_fault(GetExceptionInformation(), fault.code, fault.address, fault.access, fault.frames, fault.count,
	                     update_fault::max_frames))
	{
		return false;
	}
}

void CStalkerAnimationManager::report_fault_place(const update_fault& fault) const
{
	const u64 exe = u64(GetModuleHandleA(nullptr));
	Msg("! animation fault, NPC %d, frame %d: code 0x%x at exe+0x%llx, address used 0x%llx", u32(object().ID()),
	    Device.dwFrame, fault.code, fault.address - exe, fault.access);
	string512 calls = "";
	for (u32 i = 0; i < fault.count; ++i)
	{
		string32 call;
		xr_sprintf(call, " 0x%llx", fault.frames[i] - exe);
		xr_strcat(calls, call);
	}
	Msg("# calls, from exe:%s", calls);
	Msg("! error in stalker [%s], profile [%s] with visual [%s]", object().cNameSect().c_str(),
	    object().cast_inventory_owner()->CharacterInfo().GetSpecificCharacterId().c_str(),
	    object().cNameVisual().c_str());
}

void CStalkerAnimationManager::report_fault_state() const
{
	const CAI_Stalker& npc = object();
	const stalker_movement_manager_smart_cover& movement = npc.movement();
	const u32 body = movement.body_state();
	Msg("# step %s, body %d, mental %d, movement %d, standing %d, critically wounded %d, script animations %d",
	    m_update_step, body, u32(movement.mental_state()), u32(movement.movement_type()), int(standing()),
	    int(m_object->critically_wounded()), u32(m_script_animations.size()));
	Msg("# object handler: state %d", npc.CObjectHandler::planner().current_action_state_id());

	CInventoryItem* item = npc.inventory().ActiveItem();
	if (!item)
	{
		Msg("# no active item");
		return;
	}
	Msg("# active item [%s]", item->object().cNameSect().c_str());
	u32 slot = 0;
	if (CWeapon* weapon = smart_cast<CWeapon*>(item))
	{
		slot = weapon->animation_slot();
		Msg("# weapon: animation_slot %d, state %d, phase %d, loads round by round %d", slot, weapon->GetState(),
		    u32(weapon->GetReloadState()), int(weapon->IsTriStateReload()));
	}
	else if (CMissile* missile = smart_cast<CMissile*>(item))
	{
		slot = missile->animation_slot();
		Msg("# missile: animation_slot %d, state %d", slot, missile->GetState());
	}

	const auto& bodies = m_data_storage->m_part_animations.A;
	if (body >= bodies.size() || slot >= bodies[body].m_torso.A.size())
	{
		Msg("# there are no torso animations for this body and animation_slot");
		return;
	}
	string256 counts = "";
	for (const CAniVector& set : bodies[body].m_torso.A[slot].A)
	{
		string16 count;
		xr_sprintf(count, " %d", u32(set.A.size()));
		xr_strcat(counts, count);
	}
	Msg("# torso animations by action:%s", counts);
}

void CStalkerAnimationManager::report_fault_items() const
{
	for (CInventoryItem* item : object().inventory().m_all)
		if (item)
			Msg("# Inventory item: [%s] - %s", item->m_section_id.c_str(), item->m_name.c_str());
		else
			Msg("# Inventory item: null");
}

// Once for each NPC and cause: a fault in here usually comes back in every frame
void CStalkerAnimationManager::report_fault(const update_fault& fault)
{
	u32 cause = fault.code;
	for (u32 i = 0; i < fault.count; ++i)
		cause = cause * 31 + u32(fault.frames[i]);
	for (u32 i = 0; i < m_faults_told_count; ++i)
		if (m_faults_told[i] == cause)
			return;
	if (m_faults_told_count == sizeof(m_faults_told) / sizeof(m_faults_told[0]))
		return;
	m_faults_told[m_faults_told_count++] = cause;

	// The NPC is in a state that nobody expected: a part of the report that fails, too, must not end the game
	__try
	{
		report_fault_place(fault);
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		Msg("# this part of the report failed: place");
	}
	__try
	{
		report_fault_state();
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		Msg("# this part of the report failed: state");
	}
	__try
	{
		report_fault_items();
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		Msg("# this part of the report failed: items");
	}
}

void CStalkerAnimationManager::update()
{
	START_PROFILE("stalker/client_update/animations", PROF_CAT(Animation))
		update_fault fault;
		if (update_caught(fault))
		{
			if (m_faults_in_a_row)
			{
				Msg("# animation fault, NPC %d, frame %d: over after %d frames", u32(object().ID()), Device.dwFrame,
				    m_faults_in_a_row);
				m_faults_in_a_row = 0;
			}
			return;
		}

		++m_faults_in_a_row;
		report_fault(fault);

		/* avo: prevent game from crashing */
		global().reset();
		head().reset();
		torso().reset();
		legs().reset();
		/* avo: end */
	STOP_PROFILE
}
