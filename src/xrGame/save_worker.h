#pragma once

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <system_error>
#include <thread>

// Lets one piece of work run beside the game. Whoever needs what it leaves behind waits for it.
// start() and wait() belong to the game's thread, wait_a_while() to any
class save_worker
{
	std::mutex m_lock;
	std::condition_variable m_ended;
	std::thread m_thread;
	std::thread::id m_id;
	bool m_running = false;

public:
	~save_worker()
	{
		if (m_thread.joinable()) // the process ends; to wait for a thread while a DLL is unloaded would never end
			m_thread.detach();
	}

	// Without a thread (none could be started) the work is done here and now
	template <typename Work>
	void start(Work work)
	{
		wait();
		{
			std::lock_guard<std::mutex> guard(m_lock);
			m_running = true;
			m_id = std::thread::id();
		}
		try
		{
			m_thread = std::thread([this, work]
			{
				{
					std::lock_guard<std::mutex> guard(m_lock);
					m_id = std::this_thread::get_id();
				}
				work();
				std::lock_guard<std::mutex> guard(m_lock);
				m_running = false;
				m_ended.notify_all();
			});
		}
		catch (const std::system_error&)
		{
			work();
			std::lock_guard<std::mutex> guard(m_lock);
			m_running = false;
		}
	}

	bool running()
	{
		std::lock_guard<std::mutex> guard(m_lock);
		return m_running;
	}

	void wait()
	{
		if (m_thread.joinable())
			m_thread.join();
	}

	// After a crash: the thread that writes may be the one that crashed, or hang. false: it has not ended
	bool wait_a_while(unsigned ms)
	{
		std::unique_lock<std::mutex> guard(m_lock);
		if (m_running && m_id == std::this_thread::get_id())
			return false;
		return m_ended.wait_for(guard, std::chrono::milliseconds(ms), [this] { return !m_running; });
	}
};
