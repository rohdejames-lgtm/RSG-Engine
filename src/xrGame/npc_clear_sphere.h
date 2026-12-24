#pragma once
// "Nothing in the way within this sphere", found by one wide query and good for all smaller ones
// inside it for a while. No engine headers: tests/npc_update builds this file alone.
#include <cmath>
#include <cstdint>

class npc_clear_sphere
{
public:
	// added to the radius of the wide query, metres
	static constexpr float margin() { return 2.f; }

	npc_clear_sphere() : m_x(0.f), m_y(0.f), m_z(0.f), m_radius(0.f), m_time(0), m_state(unknown) {}

	// The wide query around this point met nothing
	void set_clear(float x, float y, float z, float radius, uint32_t now)
	{
		m_x = x;
		m_y = y;
		m_z = z;
		m_radius = radius;
		m_time = now;
		m_state = clear;
	}

	// The sphere asked about lies within the wide one
	static bool within(float dx, float dy, float dz, float radius, float wide_radius)
	{
		const float slack = wide_radius - radius - 0.01f; // a centimetre for rounding
		return (slack >= 0.f) && (dx * dx + dy * dy + dz * dz <= slack * slack);
	}

	// It met something: use the exact query until it is worth trying again
	void set_crowded(uint32_t now)
	{
		m_time = now;
		m_state = crowded;
	}

	void reset() { m_state = unknown; }

	// Whatever touches the asked sphere would have touched the wide one: |c - C| + r <= R.
	// max_age 0: never
	bool covers(float x, float y, float z, float radius, uint32_t now, uint32_t max_age) const
	{
		if ((m_state != clear) || (now - m_time >= max_age))
			return false;

		return within(x - m_x, y - m_y, z - m_z, radius, m_radius);
	}

	bool worth_trying(uint32_t now, uint32_t max_age) const
	{
		return (m_state != crowded) || (now - m_time >= max_age);
	}

private:
	enum state { unknown, clear, crowded };

	float m_x, m_y, m_z, m_radius;
	uint32_t m_time;
	state m_state;
};
