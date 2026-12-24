// The console command lua_trace_selftest, as this machine calls functions
#include "script_trace_selftest.h"
int main()
{
	char message[512];
	const bool ok = script_trace_selftest::run(message);
	printf("selftest: %s\n", message);
	return !ok;
}
