#pragma once

class ENGINE_API CObject;

namespace Feel
{
	// mt_hearing: what a listener can find out about one sound without changing anything. Worked out on several
	// cores before the sounds are given out; the listener tests what it uses of it when the sound arrives.
	struct sound_facts
	{
		const CObject* who; // the facts are about this object; 0 - there are none
		const void* p[3];
		int v[8];
		unsigned state;
		unsigned stamp;

		sound_facts() : who(0), state(0), stamp(0)
		{
			p[0] = p[1] = p[2] = 0;
			for (int i = 0; i < 8; ++i)
				v[i] = 0;
		}
	};

	class ENGINE_API Sound
	{
	public:
		virtual void feel_sound_new(CObject* who, int type, CSound_UserDataPtr user_data, const Fvector& Position,
		                            float power)
		{
		};

		// Any thread, several at once, while nothing in the game changes: reads only. "same_pair": facts this
		// listener gave about the same object earlier in this frame, or 0
		virtual void feel_sound_facts(const CObject* who, sound_facts& facts, const sound_facts* same_pair) const
		{
		};

		// feel_sound_new with the facts of feel_sound_facts for "who" (facts.who is "who" or 0)
		virtual void feel_sound_judged(CObject* who, int type, CSound_UserDataPtr user_data, const Fvector& Position,
		                            float power, const sound_facts& facts)
		{
			feel_sound_new(who, type, user_data, Position, power);
		};
	};
};
