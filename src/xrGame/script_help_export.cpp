#include "pch_script.h"
#include "script_game_object.h"
#include "script_game_object_impl.h"
#include "script_entity.h"

// Answers for scripts that run per NPC and update; all optional, no script of the game needs them.
// docs/script-help.md, tests/script_help.

static CScriptEntity* script_entity(const CScriptGameObject* object, LPCSTR member)
{
	CScriptEntity* entity = smart_cast<CScriptEntity*>(&object->object());
	if (!entity)
		ai().script_engine().script_log(ScriptStorage::eLuaMessageTypeError,
		                                "CScriptEntity : cannot access class member %s!", member);
	return entity;
}

void CScriptGameObject::set_script_sound_filter(u32 kinds, double max_distance)
{
	if (CScriptEntity* entity = script_entity(this, "set_script_sound_filter"))
		entity->m_script_sound_filter.set(kinds, max_distance);
}

void CScriptGameObject::clear_script_sound_filter()
{
	if (CScriptEntity* entity = script_entity(this, "set_script_sound_filter"))
		entity->m_script_sound_filter.clear();
}
