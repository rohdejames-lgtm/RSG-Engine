#pragma once
// lua_gc_pace 1: when the garbage collector of the game's Lua state works. Engine-free: tests/luabind_gc.
//
// LuaJIT by itself allows one more kilobyte after every step of a running cycle, so nearly every allocation in a
// script brings the next step, whenever that is, and cycles follow each other without a break.
// Here allocations get headroom, and the work is done after the last script call of a frame: as much as fits while
// the picture is still being drawn, otherwise a share that grows with the garbage that piled up, and not in frames
// that are long already. The memory in use is held near (what survived the last cycle) + start + limit. Beyond that
// LuaJIT works by itself again, as without the switch.
//
// A collection looks at everything that lives, however little garbage there is, so what it costs per kilobyte of garbage
// falls with the garbage it waits for. It waits for as much as lives (LuaJIT's own pause of 200%), as far as the arena
// has room for that. The engine's step of every frame never let LuaJIT pause.
//
// lua_gc_pace 2: also beside(), on another thread while this one cannot enter Lua (lua_gc_beside.h). Finalizers are
// left to frame(): they run destructors of the engine.
#include <lua.hpp>
#include <algorithm>

class lua_gc_pacer
{
public:
	struct settings
	{
		unsigned start_kb = 8 * 1024; // garbage before a cycle starts, at least; else as much as lives
		unsigned limit_kb = 64 * 1024; // more garbage while it runs
		unsigned arena_kb = 512 * 1024; // all the memory LuaJIT has here (xr_alloc.c)
		float free_us = 4000; // most work in one frame while the picture is drawn
		float must_us = 2000; // most work in one frame when that makes the frame longer
		float left_us = 300; // for finalizers that beside() left over
		unsigned slice = 10000; // work between two looks at the clock
	};

	// Once a frame, after its last script call. now() in microseconds. drawing(): the picture is not finished,
	// so work costs nothing. scripts_us: how long this thread has worked in this frame
	template <class Now, class Drawing>
	void frame(lua_State* L, const settings& s, Now now, Drawing drawing, float scripts_us)
	{
		if (L != m_state)
			*this = lua_gc_pacer(), m_state = L;
		const bool slow = scripts_us > m_usual_us * 1.3f;
		m_usual_us += (scripts_us - m_usual_us) * 0.05f;

		bool running = luaJIT_gc_work(L, 0, 0) != 1;
		const unsigned used = lua_gc(L, LUA_GCCOUNT, 0);
		// Whoever finished the last cycle. Not the size at its end: that has the garbage made meanwhile in it,
		// and one slow cycle would allow the next one to be slower
		if (!running)
			m_live_kb = luaJIT_gc_live(L), m_left = false;
		const unsigned room = s.arena_kb > used ? s.arena_kb - used : 0;
		const unsigned start = start_of(s, room), limit = std::max(1u, std::min(s.limit_kb, room / 4));
		const unsigned grown = used > m_live_kb ? used - m_live_kb : 0;
		// 0 = a cycle may start, 1 = no headroom left
		const float pressure = grown > start ? float(grown - start) / limit : 0.f;

		if (running || grown >= start)
		{
			float must = std::min(1.f, std::max(0.f, (pressure - 0.2f) / 0.8f)) * s.must_us;
			if (slow && pressure < 0.7f)
				must = 0;
			else if (m_left && running)
				must = std::max(must, s.left_us);
			const double begin = now();
			for (;;)
			{
				const float spent = float(now() - begin);
				const bool free = spent < s.free_us && drawing();
				if (!free && spent >= must)
					break;
				const int result = luaJIT_gc_work(L, s.slice, 1 | (free || pressure > 0.5f ? 2 : 0));
				running = result != 1;
				if (!running)
					m_live_kb = luaJIT_gc_live(L), m_left = false;
				if (result == 1 || (result == 2 && !free))
					break;
			}
		}

		const unsigned allowed = m_live_kb + start + limit, after = lua_gc(L, LUA_GCCOUNT, 0);
		// Far behind: only a little per frame, so that LuaJIT's own steps catch up inside the scripts
		luaJIT_gc_headroom(L, (allowed > after + 1024 ? allowed - after : pressure < 1.5f ? 1024 : 1) * 1024);
	}

	// Is there work for beside()? On the thread of frame()
	bool wants_beside(lua_State* L, const settings& s) const
	{
		if (L != m_state || m_left)
			return false;
		if (luaJIT_gc_work(L, 0, 0) != 1)
			return true;
		const unsigned used = lua_gc(L, LUA_GCCOUNT, 0);
		return used >= m_live_kb + start_of(s, s.arena_kb > used ? s.arena_kb - used : 0);
	}

	// On any thread while no other is in this state. Until the cycle is done, stop() or `most` slices.
	// The atomic phase may run here: at worst the owner waits for the rest of what it had to do itself
	template <class Stop>
	void beside(lua_State* L, const settings& s, Stop stop, unsigned most = 400)
	{
		for (; most && !stop(); --most)
		{
			const int result = luaJIT_gc_work(L, s.slice, 1 | 2 | 4);
			if (result == 1)
				m_live_kb = luaJIT_gc_live(L);
			m_left = result == 2;
			if (result)
				break;
		}
	}

	unsigned live_kb() const { return m_live_kb; }

private:
	unsigned start_of(const settings& s, unsigned room) const
	{
		return std::min(std::max(s.start_kb, m_live_kb), room / 4);
	}

	bool m_left = false; // beside() stopped before finalizers
	lua_State* m_state = nullptr;
	unsigned m_live_kb = 0;
	float m_usual_us = 0;
};
