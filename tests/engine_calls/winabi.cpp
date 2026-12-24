// Built with -mabi=ms by winabi.sh
#include "script_trace_selftest.h"
extern "C" int winabi_selftest(char (*message)[512]) { return script_trace_selftest::run(*message); }
