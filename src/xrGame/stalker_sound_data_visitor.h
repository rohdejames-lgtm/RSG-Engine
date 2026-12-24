////////////////////////////////////////////////////////////////////////////
//	Module 		: stalker_sound_data_visitor.h
//	Created 	: 02.02.2005
//  Modified 	: 02.02.2005
//	Author		: Dmitriy Iassenev
//	Description : Stalker sound data visitor
////////////////////////////////////////////////////////////////////////////

#pragma once

#include "sound_user_data_visitor.h"

class CAI_Stalker;
class CStalkerSoundData;

// What a listener learns from the voice of another stalker. Reads only
enum heard_voice_effect
{
	heard_voice_nothing = 0,
	heard_voice_danger, // the speaker's danger, for the listener's own list of dangers
	heard_voice_enemy, // where the speaker knows its enemy to be, for the visual memory of the listener's group
};

heard_voice_effect voice_effect(const CAI_Stalker& listener, const CAI_Stalker& speaker);
// The same for the data of a sound, any thread
heard_voice_effect voice_effect(const CAI_Stalker& listener, CSound_UserData* voice);

class CStalkerSoundDataVisitor : public CSound_UserDataVisitor
{
private:
	CAI_Stalker* m_object;

public:
	IC CStalkerSoundDataVisitor(CAI_Stalker* object);
	virtual ~CStalkerSoundDataVisitor();
	virtual void visit(CStalkerSoundData* data);
	IC CAI_Stalker& object() const;
};

#include "stalker_sound_data_visitor_inline.h"
