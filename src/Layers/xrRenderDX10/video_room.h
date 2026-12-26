#pragma once
// Is there clearly room in video memory for a texture that nothing draws yet (r4_textures_direct)?
// Without the engine: tests/video_room tries it. Not locked, the caller does that.

class video_room
{
	typedef unsigned long long u64_t;

	u64_t m_usage = 0, m_budget = 0; // the last answer of DXGI
	u64_t m_before = 0, m_since = 0; // bytes made between the last two questions, and since the last one
	unsigned m_asked = 0;
	bool m_ever_asked = false;

public:
	static const unsigned ask_every_ms = 500;

	// 60 % of what Windows gives the game, and 4 GB always stay free: the geometry of the largest level measured takes
	// 3.8 GB, and what is drawn has to fit as well. So a card with 6 GB keeps its textures in RAM as before,
	// one with 8 GB takes some, one with 12 GB most
	static u64_t limit(u64_t budget)
	{
		const u64_t keep_free = 4ull << 30;
		if (budget <= keep_free)
			return 0;
		const u64_t share = budget / 10 * 6;
		return share < budget - keep_free ? share : budget - keep_free;
	}

	// Made without asking
	void add(u64_t bytes) { m_since += bytes; }

	// true: the caller makes it in video memory. ask(usage, budget) returns false if nobody knows
	template <typename Ask>
	bool take(u64_t bytes, unsigned now, Ask&& ask)
	{
		if (!m_ever_asked || now - m_asked >= ask_every_ms)
		{
			m_ever_asked = true;
			m_asked = now;
			if (!ask(m_usage, m_budget))
				m_usage = m_budget = 0;
			// Windows may not count the newest ones yet: they are added once more. Rather too much than too little
			m_before = m_since;
			m_since = 0;
		}
		if (m_usage + m_before + m_since + bytes > limit(m_budget))
			return false;
		m_since += bytes;
		return true;
	}
};
