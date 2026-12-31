#ifndef JOBS_STANDALONE // this file is built without the precompiled header, which would skip this line
#include "stdafx.h"
#endif
#include "jobs.h"
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>
#include <xmmintrin.h>
#ifdef _WIN32
#include <windows.h>
#endif

float main_apply_budget_ms = 2.f;

struct JobRecord
{
	enum : int { Queued, Running, Ended };

	std::function<void()> fn; // belongs to whoever took the job out of Queued
	std::shared_ptr<std::atomic<bool>> cancel;
	const char* name = "";
	std::atomic<int> state{Queued};
	std::mutex guard;
	std::condition_variable ended;

	bool take()
	{
		int expected = Queued;
		return state.compare_exchange_strong(expected, Running, std::memory_order_acq_rel);
	}

	// Only after take(). What fn holds is gone before the job counts as ended
	void finish(bool run) noexcept
	{
		{
			std::function<void()> f = std::move(fn);
			fn = nullptr;
			if (run && !(cancel && cancel->load(std::memory_order_acquire)))
			{
#ifdef XR_PROFILER_WORKERS
				::xrProfiler::RegisterWorker();
#endif
				f();
			}
		}
		std::lock_guard<std::mutex> lock(guard);
		state.store(Ended, std::memory_order_release);
		ended.notify_all();
	}

	void wait()
	{
		if (take())
		{
			finish(true);
			return;
		}
		std::unique_lock<std::mutex> lock(guard);
		ended.wait(lock, [this] { return state.load(std::memory_order_relaxed) == Ended; });
	}
};

struct JobsAccess
{
	static std::shared_ptr<JobRecord>& job(JobHandle& h) { return h.job; }
	static const std::shared_ptr<JobRecord>& job(const JobHandle& h) { return h.job; }
	static const std::shared_ptr<std::atomic<bool>>& flag(const CancelToken& t) { return t.flag; }
};

namespace
{
	// A set of threads with two kinds of jobs. The low kind never holds the last free thread
	class Pool
	{
	public:
		Pool(const char* thread_name, bool background) : name(thread_name), below_normal(background) {}

		void start(unsigned count)
		{
			std::lock_guard<std::mutex> lock(guard);
			start_locked(count);
		}

		bool push(const std::shared_ptr<JobRecord>& job, bool low)
		{
			{
				std::lock_guard<std::mutex> lock(guard);
				if (stopped)
					return false;
				start_locked(0);
				queue[low].push_back(job);
			}
			wake.notify_one();
			return true;
		}

		void cancel(const std::shared_ptr<std::atomic<bool>>& flag)
		{
			std::vector<std::shared_ptr<JobRecord>> out;
			{
				std::lock_guard<std::mutex> lock(guard);
				for (auto& q : queue)
					for (size_t i = 0; i < q.size();)
						if (q[i]->cancel == flag)
						{
							out.push_back(std::move(q[i]));
							q.erase(q.begin() + i);
						}
						else
							++i;
			}
			end(out);
		}

		void stop()
		{
			std::vector<std::shared_ptr<JobRecord>> out;
			std::vector<std::thread> joined;
			{
				std::lock_guard<std::mutex> lock(guard);
				stopped = true;
				for (auto& q : queue)
				{
					out.insert(out.end(), q.begin(), q.end());
					q.clear();
				}
				joined.swap(threads);
			}
			wake.notify_all();
			end(out);
			for (std::thread& t : joined)
				t.join();
		}

	private:
		const char* const name;
		const bool below_normal;
		std::mutex guard; // all below
		std::condition_variable wake;
		std::deque<std::shared_ptr<JobRecord>> queue[2]; // [1]: the low kind
		std::vector<std::thread> threads;
		unsigned size = 0;
		unsigned low_running = 0;
		bool stopped = false;

		static void end(std::vector<std::shared_ptr<JobRecord>>& jobs)
		{
			for (auto& job : jobs)
				if (job->take())
					job->finish(false);
		}

		void start_locked(unsigned count)
		{
			if (size || stopped)
				return;
			if (!count)
			{
				// the waiting thread helps, and the pool of xr_task_group is there as well: a few are enough
				const unsigned cores = std::thread::hardware_concurrency();
				count = below_normal ? 3 : cores / 2 > 8 ? 8 : cores / 2;
			}
			size = count < 2 ? 2 : count; // one for the low kind, one that is always left for the high kind
			for (unsigned i = 0; i < size; ++i)
				threads.emplace_back([this] { work(); });
		}

		void work()
		{
			_mm_setcsr(_mm_getcsr() | 0x8040); // the float mode of the engine's threads, see xr_worker_float_mode
#ifdef _WIN32
			if (below_normal)
				SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#endif
#ifdef JOBS_STANDALONE
			(void)name;
#else
			thread_name(name);
#endif
			std::unique_lock<std::mutex> lock(guard);
			for (;;)
			{
				const bool low_allowed = low_running + 1 < size;
				const bool low = queue[0].empty();
				if (low && (queue[1].empty() || !low_allowed))
				{
					if (stopped)
						return;
					wake.wait(lock);
					continue;
				}
				std::shared_ptr<JobRecord> job = std::move(queue[low].front());
				queue[low].pop_front();
				low_running += low;
				lock.unlock();
				if (job->take()) // else a waiting thread runs it
					job->finish(true);
				job.reset();
				lock.lock();
				// This thread looks at the queues again, so a low job held back by the limit is not forgotten
				low_running -= low;
			}
		}
	};

	struct Piece
	{
		std::function<void()> fn;
		float est;
	};

	struct State
	{
		Pool frame{"X-Ray Jobs", false};
		Pool stream{"X-Ray Stream Jobs", true};
		std::atomic<unsigned> unwaited{0};
		std::mutex apply_guard; // pieces, apply_stopped
		std::deque<Piece> pieces;
		bool apply_stopped = false;
	};

	// Never destroyed: an exit without jobs_stop must not find running threads in a destructor
	State& state()
	{
		static State* s = new State;
		return *s;
	}
}

void JobHandle::drop()
{
	if (!job)
		return;
	state().unwaited.fetch_add(1, std::memory_order_relaxed);
#ifdef JOBS_STANDALONE
	fprintf(stderr, "! jobs: nobody waited for [%s]\n", job->name);
#else
	Msg("! jobs: nobody waited for [%s]", job->name);
#endif
	job->wait();
	job.reset();
}

JobHandle& JobHandle::operator=(JobHandle&& other) noexcept
{
	if (this != &other)
	{
		drop();
		job = std::move(other.job);
	}
	return *this;
}

JobHandle::~JobHandle() { drop(); }

JobHandle jobs_run(std::function<void()> fn, JobDesc desc)
{
	auto job = std::make_shared<JobRecord>();
	job->fn = std::move(fn);
	job->name = desc.name;
	if (desc.cancel)
		job->cancel = JobsAccess::flag(*desc.cancel);
	JobHandle handle;
	JobsAccess::job(handle) = job;
	Pool& pool = desc.pri <= JobPriority::Soon ? state().frame : state().stream;
	const bool low = desc.pri == JobPriority::Soon || desc.pri == JobPriority::Idle;
	if (!pool.push(job, low) && job->take())
		job->finish(true);
	return handle;
}

void jobs_wait(JobHandle handle)
{
	if (std::shared_ptr<JobRecord> job = std::move(JobsAccess::job(handle)))
		job->wait();
}

bool jobs_done(const JobHandle& handle)
{
	const auto& job = JobsAccess::job(handle);
	return !job || job->state.load(std::memory_order_acquire) == JobRecord::Ended;
}

void jobs_cancel_group(CancelToken& token)
{
	// The flag first: a job that enters a queue after the search below sees it before it runs
	const auto flag = JobsAccess::flag(token);
	flag->store(true, std::memory_order_release);
	state().frame.cancel(flag);
	state().stream.cancel(flag);
}

void main_apply(std::function<void()> fn, float est_ms)
{
	State& s = state();
	std::lock_guard<std::mutex> lock(s.apply_guard); // planted race: the test takes this line out
	if (!s.apply_stopped)
		s.pieces.push_back({std::move(fn), est_ms > 0.f ? est_ms : 0.f});
}

MainApplyStats main_apply_pump(float budget_ms)
{
	using clock = std::chrono::steady_clock;
	State& s = state();
	MainApplyStats stats;
	clock::time_point begin{};
	for (;;)
	{
		Piece piece;
		{
			std::lock_guard<std::mutex> lock(s.apply_guard);
			stats.left = unsigned(s.pieces.size());
			if (s.pieces.empty() || (stats.done && stats.ms + s.pieces.front().est > budget_ms))
				return stats;
			piece = std::move(s.pieces.front());
			s.pieces.pop_front();
		}
		if (!stats.done)
			begin = clock::now();
		piece.fn();
		piece.fn = nullptr;
		++stats.done;
		stats.ms = std::chrono::duration<float, std::milli>(clock::now() - begin).count();
	}
}

void jobs_start(unsigned frame_threads, unsigned stream_threads)
{
	state().frame.start(frame_threads);
	state().stream.start(stream_threads);
}

void jobs_stop()
{
	State& s = state();
	s.stream.stop();
	s.frame.stop();
	std::deque<Piece> dropped;
	{
		std::lock_guard<std::mutex> lock(s.apply_guard);
		s.apply_stopped = true;
		dropped.swap(s.pieces);
	}
}

unsigned jobs_unwaited() { return state().unwaited.load(std::memory_order_relaxed); }
