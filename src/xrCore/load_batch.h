#pragma once
// Files to be read ahead by a few jobs at a time, first come first served. Every item belongs to a group, and the
// thread that adds them can ask whether all of a group are read, without waiting. Always held by a shared_ptr: a job
// keeps the batch until it has left.
#include <condition_variable>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <unordered_map>

template <class Item>
class load_batch : public std::enable_shared_from_this<load_batch<Item>>
{
	struct entry
	{
		Item item;
		unsigned group;
	};
	typedef std::list<entry> entries;

	std::mutex m_guard; // everything below
	std::condition_variable m_idle;
	entries m_items; // not begun
	entries m_loaded; // kept for the thread that asks, so that no item is let go on the thread of a job
	std::unordered_map<unsigned, size_t> m_left; // group -> items not loaded yet
	unsigned m_jobs = 0; // started or about to start
	bool m_cancelled = false;

	const unsigned m_max_jobs;
	const std::function<void(const Item&)> m_load;

	void work()
	{
		entries mine;
		std::unique_lock<std::mutex> lock(m_guard);
		while (!m_cancelled && !m_items.empty())
		{
			mine.splice(mine.end(), m_items, m_items.begin());
			lock.unlock();
			m_load(mine.front().item);
			lock.lock();
			const auto left = m_left.find(mine.front().group);
			if (!--left->second)
				m_left.erase(left);
			m_loaded.splice(m_loaded.end(), mine);
		}
		--m_jobs;
		m_idle.notify_all();
	}

public:
	load_batch(unsigned max_jobs, std::function<void(const Item&)> load) : m_max_jobs(max_jobs), m_load(std::move(load)) {}

	// start(job) has to run the job on another thread
	template <class Start>
	void add(unsigned group, const Item& item, Start&& start)
	{
		{
			std::lock_guard<std::mutex> lock(m_guard);
			if (m_cancelled)
				return;
			m_items.push_back(entry{item, group});
			++m_left[group];
			if (m_jobs == m_max_jobs)
				return;
			++m_jobs;
		}
		std::shared_ptr<load_batch> self = this->shared_from_this();
		start([self]() { self->work(); });
	}

	// True when every item of the group is loaded (or it never had one). Lets go of what was loaded, of any group
	bool done(unsigned group)
	{
		entries loaded; // before the lock: let go after it
		std::lock_guard<std::mutex> lock(m_guard);
		loaded.swap(m_loaded);
		return m_left.find(group) == m_left.end();
	}

	// No item more. Those begun are finished, and no job runs any more when it returns
	void cancel()
	{
		entries rest, loaded;
		std::unique_lock<std::mutex> lock(m_guard);
		m_cancelled = true;
		m_idle.wait(lock, [this]() { return !m_jobs; });
		rest.swap(m_items);
		loaded.swap(m_loaded);
		m_left.clear();
	}
};
