#pragma once
// To be included last, in files that write errors with script_log(type, make_string(...).c_str()). Without -dbg script_log
// writes nothing, but the text was put together each time, for example whenever a script asks an item whether it is alive.
// Now the text is only made when it is written. script_quick_calls 0 = always
inline bool script_log_text_wanted()
{
#ifdef DEBUG
	return true;
#else
	return !psScriptQuickCalls || Core.isDebug();
#endif
}

#define make_string(...) (script_log_text_wanted() ? (make_string)(__VA_ARGS__) : std::string())
