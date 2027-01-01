#pragma once
// What was loaded in a frame that took long (mt_log_long_frames): files read, objects made, and how long the main and
// the game thread waited for a texture. One line in the log for such a frame, nothing for the others.
// With a paged world every frame over paged_limit_ms gets the line, with the stages of the frame and named steps.
// During the load of a level nothing is collected, load_times.h is for that.

namespace frame_loads
{
	// step: a named part of the engine's work; those under a millisecond are left out
	enum kind { object, model, motion, texture, texture_wait, sound, shader, slow_file, step, kind_count };

	extern XRCORE_API int limit_ms; // mt_log_long_frames, 0: off
	const int slow_file_ms = 20; // slow_file: a file of any kind whose opening alone took this long
	extern XRCORE_API bool paged; // a paged world is there
	const int paged_limit_ms = 50;
	// A frame that took longer than this gets its line, 0: none
	XRCORE_API int long_after();
	// Main thread, before next_frame: where the time of the frame that ends went, for its line
	XRCORE_API void stages(LPCSTR text);

	// Main thread, at the start of every frame. played: the frame that ends here was one of the running game
	XRCORE_API void next_frame(bool played);
	XRCORE_API void add(kind k, LPCSTR name, u64 ticks);
	// The calling thread is the main thread or does the work of the game thread: what it waits for holds up the frame
	XRCORE_API bool holds_frame();

	// Around the work of the game thread, whichever thread does it
	class XRCORE_API game_scope
	{
		const bool m_before;

	public:
		game_scope();
		~game_scope();
		game_scope(const game_scope&) = delete;
		game_scope& operator=(const game_scope&) = delete;
	};

	// The name has to live as long as this
	class scope
	{
		const kind m_kind;
		const LPCSTR m_name;
		const u64 m_start;

	public:
		scope(kind k, LPCSTR name) : m_kind(k), m_name(name), m_start(limit_ms ? CPU::QPC() : 0) {}
		~scope() { if (m_start) add(m_kind, m_name, CPU::QPC() - m_start); }
		scope(const scope&) = delete;
		scope& operator=(const scope&) = delete;
	};
}
