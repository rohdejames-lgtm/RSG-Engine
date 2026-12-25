#pragma once
// The name of this engine for the log, the loading screen and the debug screen (rs_stats), so that a picture shows which engine runs.
// get_modded_exes_name() stays "Modded Exes MT": scripts of mods look for it.
// "git archive" (every build is made from one) puts the commit into the line below, see export-subst in .gitattributes.
// A build straight from a working tree keeps the mark and says "not from a commit".
#define XRAY_MT_VERSION "1.2.0"

namespace engine_name
{
	constexpr char commit[] = "$Format:%h$";

	inline const char* build() { return commit[0] == '$' ? "not from a commit" : commit; }
}

// for printf-like functions: OutNext(XRAY_MT_NAME_FMT, engine_name::build())
#define XRAY_MT_NAME_FMT "RSG Engine V" XRAY_MT_VERSION "  build %s"
