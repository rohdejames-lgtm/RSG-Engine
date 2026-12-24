#pragma once
// Compare mode (ai_compare 1): the old path decides, the new answer is looked up
// beside it and the two are compared. This is the bookkeeping: counters per kind
// and the lines about differences, limited per second. No engine headers:
// tests/ai_compare builds this file alone.
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>

namespace ai_compare
{
	enum kind
	{
		kind_relation = 0, // stored relation of the snapshot against the live test
		kind_enemy, // script worker answer against the enemy callback
		kind_visible, // script worker rate x time against the visibility script's step
		kind_script, // anything a script compares through lua_workers.compare
		kind_count
	};

	inline const char* name(int k)
	{
		static const char* const names[kind_count] = {"relation", "enemy", "visible", "script"};
		return (k >= 0 && k < kind_count) ? names[k] : "?";
	}

	struct record
	{
		uint32_t frame;
		uint32_t time_ms;
		int kind;
		const char* kind_name; // for kind_script: the script's own name of the kind, may be null
		uint32_t observer_id;
		uint32_t target_id;
		const char* observer_section;
		const char* target_section;
		float old_value;
		float new_value;
		bool has_new; // false: the new path had no answer (a miss), nothing to compare
		uint32_t age_ms; // of the facts the new answer was made from
		float distance;
		int relation;
		uint32_t flags;
		uint32_t generation;
	};

	struct totals
	{
		uint64_t asked, had_answer, equal, different, different_fresh, misses, dropped_lines;
	};

	// Booleans are 0 and 1 and must be identical. Numbers (visibility steps) may
	// differ by 1e-4 of the larger one.
	inline bool same(int k, float old_value, float new_value)
	{
		if (k != kind_visible)
			return (old_value != 0.f) == (new_value != 0.f);
		if (old_value == new_value) // infinite ones, too: their difference is no number
			return true;
		if (std::isinf(old_value) || std::isinf(new_value))
			return false;
		const float larger = std::fmax(std::fabs(old_value), std::fabs(new_value));
		return std::fabs(old_value - new_value) <= 1e-4f * larger;
	}

	// For the visibility kind there is a second condition: after adding the step
	// the value must be on the same side of the threshold
	inline bool same_side(float value_before, float old_step, float new_step, float threshold)
	{
		return ((value_before + old_step) >= threshold) == ((value_before + new_step) >= threshold);
	}

	class journal
	{
	public:
		journal() : m_second(0), m_lines_this_second(0)
		{
			reset();
		}

		void reset()
		{
			for (int k = 0; k < kind_count; ++k)
			{
				m_asked[k].store(0);
				m_had[k].store(0);
				m_equal[k].store(0);
				m_different[k].store(0);
				m_fresh[k].store(0);
				m_dropped[k].store(0);
			}
			std::lock_guard<std::mutex> guard(m_lock);
			m_lines.clear();
		}

		static const char* header()
		{
			return "frame,time_ms,kind,observer_id,observer_section,target_id,target_section,old,new,age_ms,distance,relation,flags,script_generation";
		}

		// Any thread. "equal" is the caller's verdict (same(), and same_side() where it applies);
		// "frame_ms" tells a difference of a fresh answer from one of an old answer.
		void add(const record& r, bool equal, uint32_t frame_ms, uint32_t max_lines_per_second)
		{
			const int k = r.kind;
			m_asked[k].fetch_add(1, std::memory_order_relaxed);
			if (!r.has_new)
				return;
			m_had[k].fetch_add(1, std::memory_order_relaxed);
			if (equal)
			{
				m_equal[k].fetch_add(1, std::memory_order_relaxed);
				return;
			}
			m_different[k].fetch_add(1, std::memory_order_relaxed);
			if (r.age_ms <= frame_ms)
				m_fresh[k].fetch_add(1, std::memory_order_relaxed);

			char line[512];
			snprintf(line, sizeof(line), "%u,%u,%s,%u,%s,%u,%s,%g,%g,%u,%.2f,%d,%u,%u", r.frame, r.time_ms,
			         (r.kind == kind_script && r.kind_name) ? r.kind_name : name(k), unsigned(r.observer_id),
			         r.observer_section ? r.observer_section : "", unsigned(r.target_id),
			         r.target_section ? r.target_section : "", double(r.old_value), double(r.new_value), r.age_ms,
			         double(r.distance), r.relation, r.flags, r.generation);

			std::lock_guard<std::mutex> guard(m_lock);
			const uint32_t second = r.time_ms / 1000;
			if (second != m_second)
			{
				m_second = second;
				m_lines_this_second = 0;
			}
			if (m_lines_this_second >= max_lines_per_second)
			{
				m_dropped[k].fetch_add(1, std::memory_order_relaxed);
				return;
			}
			++m_lines_this_second;
			m_lines.push_back(line);
		}

		// The lines since the last call, for whoever writes the file
		void take_lines(std::vector<std::string>& out)
		{
			out.clear();
			std::lock_guard<std::mutex> guard(m_lock);
			out.swap(m_lines);
		}

		// Counters since the last reset
		void read(int k, totals& t) const
		{
			t.asked = m_asked[k].load(std::memory_order_relaxed);
			t.had_answer = m_had[k].load(std::memory_order_relaxed);
			t.equal = m_equal[k].load(std::memory_order_relaxed);
			t.different = m_different[k].load(std::memory_order_relaxed);
			t.different_fresh = m_fresh[k].load(std::memory_order_relaxed);
			t.dropped_lines = m_dropped[k].load(std::memory_order_relaxed);
			t.misses = t.asked - t.had_answer;
		}

		static int format(char* buffer, size_t size, int k, const totals& t)
		{
			return snprintf(buffer, size,
			                "%-8s asked %llu, had an answer %llu, equal %llu, different %llu (fresh answer: %llu), misses %llu, lines dropped %llu",
			                name(k), (unsigned long long)t.asked, (unsigned long long)t.had_answer,
			                (unsigned long long)t.equal, (unsigned long long)t.different,
			                (unsigned long long)t.different_fresh, (unsigned long long)t.misses,
			                (unsigned long long)t.dropped_lines);
		}

	private:
		std::atomic<uint64_t> m_asked[kind_count], m_had[kind_count], m_equal[kind_count], m_different[kind_count],
			m_fresh[kind_count], m_dropped[kind_count];
		std::mutex m_lock;
		std::vector<std::string> m_lines;
		uint32_t m_second;
		uint32_t m_lines_this_second;
	};
}
