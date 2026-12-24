#pragma once
#include <atomic>
#include <utility>

// mt_hearing_ahead: who hears the sounds of the last frame, worked out while the main thread is still in the start of
// this frame, where the other cores have little to do. hearing_batch.h does the same after the start, with the game thread waiting.
//
//   begin    main thread, before anything of the frame has moved: notes the sounds and where every listener near them is
//   work     a task beside the start: distance, loudness, what stands between. Reads nothing but what begin() noted and the
//            occlusion model of the level, so nothing the main thread does meanwhile can disturb it
//   finish   game thread, after the start: the events, in the order of hearing_batch. Sounds that were stopped and listeners
//            that are gone meanwhile are dropped here, as they are when they are registered after the start
//
// Which thread does a sound never decides anything, and the random points of the rays come from a row of its own.
//
// World: types source, found, dest, point, region (add(source); search(list)); place(found, point&, radius&): false for no listener;
// reaches(source, point, radius, power&); occluders; ray_target(source); occlusion(point, point); then for finish
// expect(source), sounds(source), listener(found), misses(source, dest, power), push(dest, source, power).
// Parallel: (count, body) calls body(0 .. count - 1), in any order and at the same time.
template <typename World>
class hearing_ahead
{
	struct listener
	{
		typename World::point at;
		float radius;
	};

	struct ear
	{
		size_t who;
		typename World::point target;
		float clear; // with nothing between
		float power;
	};

	struct sound
	{
		typename World::source source;
		xr_vector<ear> ears;
	};

	enum { rays_per_job = 16 };
	enum state { nothing, noted, working, done };

	xr_vector<sound> m_sounds; // the first m_count are in use, the others keep their memory
	size_t m_count = 0;
	xr_vector<typename World::found> m_found;
	xr_vector<listener> m_listeners; // entry for entry
	xr_vector<ear*> m_rays;
	std::atomic<int> m_state{nothing};

public:
	bool empty() const { return !m_count; }

	void add(const typename World::source& source)
	{
		if (m_count == m_sounds.size())
			m_sounds.resize(m_count + 1);
		m_sounds[m_count++].source = source;
	}

	// The search takes the listeners around all sounds at once; the order is the one a search for each sound finds them in
	void begin()
	{
		typename World::region region;
		for (size_t index = 0; index < m_count; ++index)
			region.add(m_sounds[index].source);
		m_found.clear();
		region.search(m_found);
		m_listeners.clear();
		for (size_t i = 0; i < m_found.size(); ++i)
		{
			listener L;
			if (!World::place(m_found[i], L.at, L.radius))
				continue;
			if (m_listeners.size() != i)
				std::swap(m_found[m_listeners.size()], m_found[i]);
			m_listeners.push_back(L);
		}
		m_state.store(noted, std::memory_order_release);
	}

	// False: work() has yet to end on another thread
	bool ready() const { return m_state.load(std::memory_order_acquire) == done; }

	// On whichever thread comes first: the task, or the one that needs the result. A task that comes too late finds nothing to do
	template <typename Parallel>
	void work(World& world, const Parallel& parallel)
	{
		int expected = noted;
		if (!m_state.compare_exchange_strong(expected, working, std::memory_order_acq_rel))
			return;
		trace(world, parallel);
		m_state.store(done, std::memory_order_release);
	}

private:
	template <typename Parallel>
	void trace(World& world, const Parallel& parallel)
	{
		sound* const sounds = m_sounds.data();
		const listener* const listeners = m_listeners.data();
		const size_t count = m_listeners.size();
		parallel(m_count, [&world, sounds, listeners, count](size_t index)
		{
			sound& S = sounds[index];
			S.ears.clear();
			for (size_t i = 0; i < count; ++i)
			{
				ear E;
				if (!world.reaches(S.source, listeners[i].at, listeners[i].radius, E.clear) || !(E.clear > World::least()))
					continue;
				E.who = i;
				E.power = E.clear;
				S.ears.push_back(E);
			}
		});

		if (!world.occluders())
			return;

		m_rays.clear();
		for (size_t index = 0; index < m_count; ++index)
			for (size_t i = 0; i < sounds[index].ears.size(); ++i)
			{
				ear& E = sounds[index].ears[i];
				E.target = world.ray_target(sounds[index].source);
				m_rays.push_back(&E);
			}

		const size_t all = m_rays.size();
		ear* const* const rays = m_rays.data();
		parallel((all + rays_per_job - 1) / rays_per_job, [&world, rays, listeners, all](size_t job)
		{
			const size_t end = (job + 1) * rays_per_job < all ? (job + 1) * rays_per_job : all;
			for (size_t i = job * rays_per_job; i < end; ++i)
				rays[i]->power *= world.occlusion(listeners[rays[i]->who].at, rays[i]->target);
		});
	}

public:
	// mt_hearing 3: before the first misses() of the frame
	void expect(World& world) const
	{
		for (size_t index = 0; index < m_count; ++index)
			world.expect(m_sounds[index].source);
	}

	// ready()
	void finish(World& world)
	{
		for (size_t index = 0; index < m_count; ++index)
		{
			sound& S = m_sounds[index];
			if (world.sounds(S.source))
				for (size_t i = 0; i < S.ears.size(); ++i)
				{
					const ear& E = S.ears[i];
					if (!(E.power > World::least()))
						continue;
					const typename World::dest dest = World::listener(m_found[E.who]);
					if (dest && !world.misses(S.source, dest, E.clear))
						world.push(dest, S.source, E.power);
				}
			S.ears.clear();
			S.source = typename World::source();
		}
		m_count = 0;
		m_found.clear();
		m_state.store(nothing, std::memory_order_relaxed);
	}
};
