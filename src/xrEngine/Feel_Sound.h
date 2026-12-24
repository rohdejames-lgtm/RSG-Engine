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

		// mt_hearing 2: what the listener will do with the sound, see feel_sound_judge
		unsigned order; // which of the listener's sounds of this frame, from 0
		unsigned before; // the listener's: a sound before this one + 1, or 0
		unsigned turn; // when it was judged
		unsigned now; // when it is given out, set by the level; 0 - mt_hearing 1
		int type;
		float power; // as it arrives
		float loud; // as the listener takes it
		float threshold; // of the listener, after this sound
		unsigned answer_asked, answer_until; // "is this my enemy", as it is remembered
		unsigned source_vertex;
		Fvector source_at;

		sound_facts() : who(0), state(0), stamp(0), order(0), before(0), turn(0), now(0), type(0), power(0.f), loud(0.f),
		                threshold(0.f), answer_asked(0), answer_until(0), source_vertex(0)
		{
			source_at.set(0.f, 0.f, 0.f);
			p[0] = p[1] = p[2] = 0;
			for (int i = 0; i < 8; ++i)
				v[i] = 0;
		}
	};

	// mt_hearing 2: one of the sounds a listener gets in this frame
	struct sound_given
	{
		const CObject* who;
		int type;
		float power;
		bool plain; // false: already over, nobody gets it
		CSound_UserData* voice; // or 0
		sound_facts* facts; // empty when the listener gets it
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

		// mt_hearing 2. Any thread, but one per listener, while nothing in the game changes: all sounds this listener
		// gets in this frame, in their order. It may write to the facts and to what is only its own and only for this;
		// "turn" belongs into facts.turn
		virtual void feel_sound_judge(const sound_given* sounds, size_t count, unsigned turn)
		{
		};

		// mt_hearing 2, game thread: does what feel_sound_judge decided about this sound, when that still stands. True:
		// done; no script has run and nothing has changed that another listener's judgement can depend on. False: nothing
		// was done, feel_sound_judged has to follow
		virtual bool feel_sound_take(CObject* who, int type, const CSound_UserDataPtr& user_data, const Fvector& Position,
		                             float power, const sound_facts& facts)
		{
			return false;
		};

		// mt_hearing 3. Any thread, several at once, reads only: true when a sound of "who" without voice data makes no
		// difference to this listener, however little of "power" is left behind walls. No sound of this frame is louder
		// than "loudest"
		virtual bool feel_sound_misses(const CObject* who, int type, float power, float loudest) const
		{
			return false;
		};

		// feel_sound_new with the facts of feel_sound_facts for "who" (facts.who is "who" or 0).
		// False: nothing has changed that another listener's judgement of this frame can depend on
		virtual bool feel_sound_judged(CObject* who, int type, CSound_UserDataPtr user_data, const Fvector& Position,
		                            float power, const sound_facts& facts)
		{
			feel_sound_new(who, type, user_data, Position, power);
			return true;
		};
	};
};
