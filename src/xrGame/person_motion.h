#pragma once

// A different walk for each person: an animation file may hold extra versions of a motion, named <name>_p1, <name>_p2 and so on
namespace person_motion
{
	// the versions of one motion, _p1 first; ends at the first number that is missing
	template <class KINEMATICS, class VECTOR>
	void load_versions(KINEMATICS* kinematics, const char* name, VECTOR& versions)
	{
		versions.clear();
		string256 S;
		for (int i = 1; ; ++i)
		{
			xr_sprintf(S, "%s_p%d", name, i);
			auto motion = kinematics->ID_Cycle_Safe(S);
			if (!motion)
				return;
			versions.push_back(motion);
		}
	}

	// the versions of the motion that CAniVector keeps at index 1: its second existing number
	template <class KINEMATICS, class VECTOR>
	void load_second(KINEMATICS* kinematics, const char* base_name, VECTOR& versions)
	{
		versions.clear();
		string256 S;
		for (int i = 0, found = 0; i < 10; ++i)
		{
			xr_sprintf(S, "%s%d", base_name, i);
			if (!kinematics->ID_Cycle_Safe(S) && !kinematics->ID_FX_Safe(S))
				continue;
			if (++found == 2)
				return load_versions(kinematics, S, versions);
		}
	}

	// The number comes from the legs, so that the upper body always follows them. 0: the usual motion
	inline u32 number(u32 person, u32 legs_versions) { return legs_versions ? person % legs_versions + 1 : 0; }

	template <class MOTION, class VECTOR>
	MOTION select(const MOTION& usual, const VECTOR& versions, u32 number)
	{
		return number && number <= versions.size() ? versions[number - 1] : usual;
	}
}
