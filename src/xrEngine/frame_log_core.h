#pragma once
// mt_frame_log 1: where a frame's time goes, main thread and game thread side by side. Times in ms.
// No engine calls, tests/thread_split covers it
#include <algorithm>
#include <cstdio>
#include <vector>

namespace frame_log
{
	// Stamps of one frame. Every field has one writer, and all are read after the joins of the frame
	struct stamps
	{
		enum game_stage { game_begin, game_scheduler, game_parallel, game_frame_mt, game_gc, game_end, game_count };
		enum { bones, particles, pre_render, parallel_render, task_count };

		unsigned long long start; // on_idle
		unsigned long long update; // objects destroyed, FrameMove begins
		unsigned long long prepare; // FrameMove ended: particle lists, matrices, starting tasks
		unsigned long long launch; // the game thread was started
		unsigned long long reflex[2]; // the wait Reflex asks for, 0 without one; before "update" or before "launch"
		unsigned long long render[2];
		unsigned long long present[2]; // CRenderDevice::End
		unsigned long long joined_bones, joined;
		unsigned long long game[game_count];
		unsigned long long task[task_count][2];
		int main_cache, game_cache; // L3 cache at launch / game_begin
	};

	enum column
	{
		frame, destroy, frame_move, prepare_tasks, reflex_wait, limit, render_time, present_time, wait_bones, wait_game,
		game_delay, game_time, game_hud, game_sched, game_par, game_mt, game_lua_gc, bones_time, particles_time,
		pre_render_time, parallel_render_time, serial_time, pipelined, column_count
	};

	inline const char* name(int c)
	{
		static const char* const names[column_count] = {
			"frame", "main: destroy objects", "main: FrameMove", "main: matrices, starting tasks",
			"main: Reflex wait", "main: frame limit",
			"main: render", "main:   of it End/Present", "main: wait for bones", "main: wait for game and tasks",
			"game: start delay", "game: total", "game:   hud, sound events", "game:   scheduler (AI, scripts)",
			"game:   seqParallel", "game:   seqFrameMT (physics, sound)", "game:   Lua GC", "task: bones", "task: particles",
			"task: rain", "task: occlusion, grass", "serial part (nothing beside it)", "bound: render one frame behind"
		};
		return names[c];
	}

	class table
	{
	public:
		// The times of one frame; "next" is the start of the following frame
		static void split(const stamps& s, unsigned long long next, double ms_per_tick, float (&v)[column_count])
		{
			const auto ms = [ms_per_tick](unsigned long long from, unsigned long long to)
			{
				return from && to > from ? float((to - from) * ms_per_tick) : 0.f;
			};
			const auto* g = s.game;
			v[frame] = ms(s.start, next);
			v[destroy] = ms(s.start, s.update);
			v[frame_move] = ms(s.update, s.prepare);
			v[prepare_tasks] = ms(s.prepare, s.launch);
			// The wait of Reflex is no work: its own row, and not in the row of the place where it is taken
			// (reflex_sleep_first 1: before the objects are destroyed, 0: before the tasks start)
			v[reflex_wait] = ms(s.reflex[0], s.reflex[1]);
			if (v[reflex_wait] > 0)
			{
				float& around = s.reflex[0] < s.update ? v[destroy] : v[prepare_tasks];
				around = (std::max)(0.f, around - v[reflex_wait]);
			}
			v[limit] = ms(s.launch, s.render[0]);
			v[render_time] = ms(s.render[0], s.render[1]);
			v[present_time] = ms(s.present[0], s.present[1]);
			v[wait_bones] = ms(s.render[1], s.joined_bones);
			v[wait_game] = ms(s.joined_bones, s.joined);
			v[game_delay] = ms(s.launch, g[stamps::game_begin]);
			v[game_time] = ms(g[stamps::game_begin], g[stamps::game_end]);
			v[game_hud] = ms(g[stamps::game_begin], g[stamps::game_scheduler]);
			v[game_sched] = ms(g[stamps::game_scheduler], g[stamps::game_parallel]);
			v[game_par] = ms(g[stamps::game_parallel], g[stamps::game_frame_mt]);
			v[game_mt] = ms(g[stamps::game_frame_mt], g[stamps::game_gc]);
			v[game_lua_gc] = ms(g[stamps::game_gc], g[stamps::game_end]);
			for (int t = 0; t < stamps::task_count; ++t)
				v[bones_time + t] = ms(s.task[t][0], s.task[t][1]);
			// What nothing runs beside: the frame without the part between the start of the tasks and the last join
			v[serial_time] = (std::max)(0.f, v[frame] - ms(s.launch, s.joined));
			// If a render thread drew the last frame while the game computes the next, with no cost for copies
			v[pipelined] = (std::max)(v[render_time], v[serial_time] + v[game_time]);
		}

		// One long frame: the parts of a millisecond and more, and what lies in none of the main thread's parts
		static void long_frame(const float (&v)[column_count], char* to, size_t size)
		{
			float outside = v[frame];
			for (const int c : {destroy, frame_move, prepare_tasks, reflex_wait, limit, render_time, wait_bones, wait_game})
				outside -= v[c];
			size_t used = 0;
			const auto part = [&](const char* what, float ms)
			{
				if (ms < 1.f || used + 1 >= size)
					return;
				const int n = std::snprintf(to + used, size - used, "%s%s %.1f", used ? "; " : "", what, ms);
				used += n > 0 ? size_t(n) : 0;
			};
			if (size)
				to[0] = 0;
			for (int c = destroy; c < serial_time; ++c)
				part(name(c), v[c]);
			part("outside the stages", outside);
		}

		void add(const stamps& s, unsigned long long next, double ms_per_tick)
		{
			row r;
			float* v = r.v;
			split(s, next, ms_per_tick, r.v);
			// Longer than a tenth of a ms: the main thread stood still for the game thread
			r.game_bound = v[wait_bones] + v[wait_game] > 0.1f;
			r.same = s.main_cache < 0 || s.game_cache < 0 ? -1 : s.main_cache == s.game_cache;
			r.moved = !rows.empty() && s.main_cache >= 0 && s.main_cache != last_main;
			last_main = s.main_cache;
			rows.push_back(r);
		}

		size_t size() const { return rows.size(); }
		void clear() { rows.clear(); }

		float mean(int c) const
		{
			double sum = 0;
			for (const row& r : rows)
				sum += r.v[c];
			return rows.empty() ? 0.f : float(sum / rows.size());
		}

		// p: 0 to 1, the smallest value that this share of the frames does not exceed
		float percentile(int c, double p)
		{
			if (rows.empty())
				return 0;
			sorted.clear();
			for (const row& r : rows)
				sorted.push_back(r.v[c]);
			size_t at = size_t(p * sorted.size());
			if (at >= sorted.size())
				at = sorted.size() - 1;
			std::nth_element(sorted.begin(), sorted.begin() + at, sorted.end());
			return sorted[at];
		}

		// print(const char* line)
		template <class Print>
		void write(Print print)
		{
			if (rows.empty())
				return;
			char line[200];
			std::snprintf(line, sizeof(line), "* mt_frame_log, %u frames: mean, median, 95%% ms", unsigned(rows.size()));
			print(line);
			for (int c = 0; c < column_count; ++c)
			{
				const float m = mean(c), half = percentile(c, 0.5), high = percentile(c, 0.95);
				std::snprintf(line, sizeof(line), "*   %-36s %7.3f %7.3f %7.3f", name(c), m, half, high);
				print(line);
			}
			unsigned waited = 0, same = 0, known = 0, moved = 0;
			for (const row& r : rows)
			{
				waited += r.game_bound;
				known += r.same >= 0;
				same += r.same == 1;
				moved += r.moved;
			}
			const double all = 100. / rows.size();
			std::snprintf(line, sizeof(line), "*   main thread waited in %.1f%% of the frames; bound for a render thread: %.1f fps, now %.1f fps",
				waited * all, mean(pipelined) > 0 ? 1000 / mean(pipelined) : 0, mean(frame) > 0 ? 1000 / mean(frame) : 0);
			print(line);
			if (known)
			{
				std::snprintf(line, sizeof(line), "*   main and game thread on the same L3 cache in %.1f%% of the frames; the main thread changed its cache in %.2f%%",
					100. * same / known, moved * all);
				print(line);
			}
		}

	private:
		struct row
		{
			float v[column_count];
			signed char same;
			bool game_bound;
			bool moved;
		};
		std::vector<row> rows;
		std::vector<float> sorted;
		int last_main = -1;
	};
}
