#pragma once
// Where the time of a level load goes: a line in the log for every step and a total at the end.
// Steps may lie in each other and may run on several threads. The names have to be literals.

namespace load_times
{
	XRCORE_API void begin(); // CApplication::LoadBegin
	XRCORE_API void end(); // CApplication::LoadEnd, writes the lines

	class XRCORE_API step
	{
		const char* const m_name;
		const u64 m_start;
		const u32 m_load; // the load it began in, 0: none
		const u32 m_depth;

	public:
		explicit step(const char* name);
		~step();
		step(const step&) = delete;
		step& operator=(const step&) = delete;
	};
}
