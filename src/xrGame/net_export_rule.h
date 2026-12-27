#pragma once
// net_update_when_changed: what an NPC or monster wrote to its ALife record last time, and whether it has to write
// again. No engine headers: tests/net_export_rule builds this file alone.
#include <cstdint>

struct net_export_rule
{
	// what the record is made of, but for the two distances to the graph point: those follow within "longest"
	struct facts
	{
		uint32_t stamp = 0; // of the last scheduled update: place and angles are from there
		float health = 0.f;
		uint32_t team_squad_group = 0;
		uint32_t game_vertex = 0;
		const void* dialog = nullptr; // a shared string: the same pointer is the same text

		bool operator==(const facts& other) const
		{
			// a health that is no number is never the same: written every time, as before
			return stamp == other.stamp && health == other.health && team_squad_group == other.team_squad_group &&
			       game_vertex == other.game_vertex && dialog == other.dialog;
		}
	};

	// ms: the longest time without a copy, for the distances to the graph point, which change with every step
	static constexpr uint32_t longest = 500;

	// True: write now; it is remembered. everything: a save, a level change or going offline wants all records
	// as they are in this frame. The first copy comes at once, the second up to "longest" earlier, by the id, so
	// that those who came online together do not write together for ever.
	bool due(uint32_t now, uint32_t id, const facts& current, bool everything)
	{
		if (m_known && !everything && current == m_last && (now - m_time < longest))
			return false;

		m_time = m_known ? now : now - id % longest;
		m_known = true;
		m_last = current;
		return true;
	}

	void forget() { m_known = false; }

private:
	facts m_last;
	uint32_t m_time = 0;
	bool m_known = false;
};
