#pragma once
// One thread that runs the same job once per call, for work that must not wait for a free pool worker and that
// can be given a place of its own (mt_game_thread, mt_ccd). Standard library only, tests/thread_split covers it
#include <condition_variable>
#include <mutex>

class job_thread
{
public:
	typedef void (*job_t)();

	// Body of the thread. "before" runs in front of every job, on this thread
	void loop(job_t before)
	{
		std::unique_lock<std::mutex> lock(m_mutex);
		m_alive = true;
		m_changed.notify_all();
		for (;;)
		{
			m_changed.wait(lock, [this] { return m_job || m_stop; });
			if (!m_job)
				break;
			const job_t job = m_job;
			lock.unlock();
			if (before)
				before();
			job();
			lock.lock();
			m_job = nullptr;
			m_changed.notify_all();
		}
		m_alive = false;
		m_changed.notify_all();
	}

	// One caller. The job before must have been waited for
	void run(job_t job)
	{
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			m_job = job;
		}
		m_changed.notify_all();
	}

	// Everything the job wrote is visible after this. Returns at once if nothing runs
	void wait()
	{
		std::unique_lock<std::mutex> lock(m_mutex);
		m_changed.wait(lock, [this] { return !m_job; });
	}

	// Finishes the job that was given, ends the thread and waits for it. Only after loop was started
	void stop()
	{
		std::unique_lock<std::mutex> lock(m_mutex);
		m_changed.wait(lock, [this] { return m_alive; });
		m_stop = true;
		m_changed.notify_all();
		m_changed.wait(lock, [this] { return !m_alive; });
	}

private:
	std::mutex m_mutex;
	std::condition_variable m_changed;
	job_t m_job = nullptr;
	bool m_stop = false;
	bool m_alive = false;
};
