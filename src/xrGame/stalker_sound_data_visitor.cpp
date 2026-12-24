////////////////////////////////////////////////////////////////////////////
//	Module 		: stalker_sound_data_visitor.cpp
//	Created 	: 02.02.2005
//  Modified 	: 02.02.2005
//	Author		: Dmitriy Iassenev
//	Description : Stalker sound data visitor
////////////////////////////////////////////////////////////////////////////

#include "pch_script.h"
#include "stalker_sound_data_visitor.h"
#include "ai/stalker/ai_stalker.h"
#include "stalker_sound_data.h"
#include "agent_manager.h"
#include "agent_member_manager.h"
#include "memory_manager.h"
#include "hit_memory_manager.h"
#include "visual_memory_manager.h"
#include "enemy_manager.h"
#include "danger_manager.h"

CStalkerSoundDataVisitor::~CStalkerSoundDataVisitor()
{
}

heard_voice_effect voice_effect(const CAI_Stalker& listener, const CAI_Stalker& speaker)
{
	if (listener.memory().enemy().selected())
		return (heard_voice_nothing);

	if (listener.is_relation_enemy(&speaker))
		return (heard_voice_nothing);

	const CEntityAlive* const enemy = speaker.memory().enemy().selected();
	if (!enemy)
	{
		if (!listener.memory().danger().selected() && speaker.memory().danger().selected())
			return (heard_voice_danger);
		return (heard_voice_nothing);
	}

	if (enemy->getDestroy())
		return (heard_voice_nothing);

	if (!listener.is_relation_enemy(enemy))
		return (heard_voice_nothing);

	if (!speaker.g_Alive())
		return (heard_voice_nothing);

	if (!listener.g_Alive())
		return (heard_voice_nothing);

	return (heard_voice_enemy);
}

namespace
{
	// A speaker that is gone does not let itself be visited: nothing
	class CVoiceQuestion : public CSound_UserDataVisitor
	{
	public:
		const CAI_Stalker& m_listener;
		heard_voice_effect m_effect;

		CVoiceQuestion(const CAI_Stalker& listener) : m_listener(listener), m_effect(heard_voice_nothing)
		{
		}

		virtual void visit(CStalkerSoundData* data) { m_effect = voice_effect(m_listener, data->object()); }
	};
}

heard_voice_effect voice_effect(const CAI_Stalker& listener, CSound_UserData* voice)
{
	CVoiceQuestion question(listener);
	voice->accept(&question);
	return (question.m_effect);
}

// mt_hearing 2 lets this run between judgements: it must not call a script, and write nothing that
// CSoundMemoryManager::decide reads, but for the visual memory, which commit() looks at again
void CStalkerSoundDataVisitor::visit(CStalkerSoundData* data)
{
	switch (voice_effect(object(), data->object()))
	{
	case heard_voice_danger:
		object().memory().danger().add(*data->object().memory().danger().selected());
		break;
	case heard_voice_enemy:
#ifdef DEBUG
		Msg("%s : Adding fiction hit by sound info from stalker %s", *object().cName(), *data->object().cName());
#endif //#ifdef DEBUG
		object().memory().make_object_visible_somewhen(data->object().memory().enemy().selected(),
		                                               data->object().memory());
		break;
	default:
		break;
	}
}
