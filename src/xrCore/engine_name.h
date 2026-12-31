#pragma once
#include <chrono>
// The name of this engine for the log, the loading screen and the debug screen (rs_stats), so that a picture shows which engine runs.
// get_modded_exes_name() stays "Modded Exes MT": scripts of mods look for it.
// "git archive" (every build is made from one) puts the commit into the line below, see export-subst in .gitattributes.
// A build straight from a working tree keeps the mark and says "not from a commit".
#define XRAY_MT_VERSION "2.0.59"
// tools\build.ps1 writes the commit of the tree it builds into this file (ignored by git)
#if __has_include("engine_commit.generated.h")
#include "engine_commit.generated.h"
#endif

namespace engine_name
{
	constexpr char commit[] = "$Format:%h$";

	inline const char* build()
	{
#ifdef XRAY_MT_COMMIT
		return XRAY_MT_COMMIT;
#else
		return commit[0] == '$' ? "not from a commit" : commit;
#endif
	}

	// a line for the loading screen and the debug screen, another one at every start of the game, the same one until it ends
	inline const char* splash()
	{
		static constexpr const char* lines[] = {
			"Get out of here, stalker!",
			"Now with 100% more anomalies!",
			"Cheeki breeki approved!",
			"The bloodsucker is right behind you!",
			"Runs on vodka and canned meat!",
			"More threads than a bandit's tracksuit!",
			"Do not lick the artifacts!",
			"The Wish Granter wished for more fps!",
			"Sidorovich still won't give a discount!",
			"Bring bolts. Lots of bolts!",
			"The dead bodies finally lie still!",
			"Mind the Burner!",
			"Your Geiger counter is just happy to see you!",
			"Warranty void in the Zone!",
			"Snorks hate this one weird trick!",
			"No controllers were harmed in this build!",
			"Free anti-rads with every crash. We ran out of crashes!",
			"Powered by a slightly used reactor!",
			"Emission in 3... 2... just kidding!",
			"Quicksave early, quicksave often!",
			"Is that a tushkano in your backpack?",
			"The Monolith calls. Let it go to voicemail!",
			"Barely radioactive!",
			"Boars have the right of way!",
			"That campfire guitar is out of tune!",
			"Your weapon is fine. It is only a little jammed!",
			"32 threads walk into the Bar...",
			"Pseudogiants skip leg day never!",
			"Trust no one. Especially the crates!",
			"It's not a bug, it's an anomaly!",
		};
		static const char* const line = lines[(unsigned long long)std::chrono::system_clock::now().time_since_epoch().count() / 1000 % (sizeof(lines) / sizeof(*lines))];
		return line;
	}
}

// for printf-like functions: OutNext(XRAY_MT_NAME_FMT, engine_name::build())
#define XRAY_MT_NAME_FMT "RSG Engine V" XRAY_MT_VERSION "  build %s"
// for the screens: OutNext(XRAY_MT_SPLASH_FMT, engine_name::splash()). The build stays in the log
#define XRAY_MT_SPLASH_FMT "RSG Engine V" XRAY_MT_VERSION "  %s"
