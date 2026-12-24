#pragma once

// mt_hearing: who hears the sounds of a frame, worked out for all of them at once. In the order of
// IGame_Level::SoundEvent_Register, which does it for one sound:
//   on several cores, a sound each:    the objects around it, distance and loudness
//   here, in the old order:            the random point each listener's ray goes to (one row of random numbers)
//   on several cores, some rays each:  what stands between
//   here, in the old order:            the events
// So the events and their loudness are those of one sound after the other. The caller waits and works along.
// mt_hearing 3: a listener to whom a sound makes no difference even without anything between gets no ray and no event.
// Its random point is taken all the same, so the other rays are the same ones.
//
// World: types source, found, dest, point; expect (all sources first), query, listen, misses, occluders, ray_target, occlusion, push as below.
// Parallel: (count, body) calls body(0 .. count - 1), in any order and at the same time.
template <typename World>
class hearing_batch
{
	struct ear
	{
		typename World::dest dest;
		typename World::point at, target;
		float power;
		bool missed;
	};

	struct sound
	{
		typename World::source source;
		xr_vector<typename World::found> found;
		xr_vector<ear> ears;
	};

	enum { rays_per_job = 16 };

	xr_vector<sound> m_sounds; // the first m_count are in use, the others keep their memory
	xr_vector<ear*> m_rays;
	size_t m_count = 0;

public:
	bool empty() const { return !m_count; }

	void add(const typename World::source& source)
	{
		if (m_count == m_sounds.size())
			m_sounds.resize(m_count + 1);
		m_sounds[m_count++].source = source;
	}

	void expect(World& world) const
	{
		for (size_t index = 0; index < m_count; ++index)
			world.expect(m_sounds[index].source);
	}

	template <typename Parallel>
	void run(World& world, const Parallel& parallel)
	{
		sound* const sounds = m_sounds.data();
		expect(world);
		parallel(m_count, [&world, sounds](size_t index)
		{
			sound& S = sounds[index];
			S.ears.clear();
			world.query(S.source, S.found);
			for (size_t i = 0; i < S.found.size(); ++i)
			{
				ear E;
				if (world.listen(S.source, S.found[i], E.dest, E.at, E.power) && E.power > World::least())
				{
					E.missed = world.misses(S.source, E.dest, E.power);
					S.ears.push_back(E);
				}
			}
		});

		if (world.occluders())
		{
			m_rays.clear();
			for (size_t index = 0; index < m_count; ++index)
				for (size_t i = 0; i < sounds[index].ears.size(); ++i)
				{
					ear& E = sounds[index].ears[i];
					E.target = world.ray_target(sounds[index].source);
					if (!E.missed)
						m_rays.push_back(&E);
				}

			const size_t count = m_rays.size();
			ear* const* const rays = m_rays.data();
			parallel((count + rays_per_job - 1) / rays_per_job, [&world, rays, count](size_t job)
			{
				const size_t end = (job + 1) * rays_per_job < count ? (job + 1) * rays_per_job : count;
				for (size_t i = job * rays_per_job; i < end; ++i)
					rays[i]->power *= world.occlusion(rays[i]->at, rays[i]->target);
			});
		}

		for (size_t index = 0; index < m_count; ++index)
		{
			sound& S = sounds[index];
			for (size_t i = 0; i < S.ears.size(); ++i)
				if (!S.ears[i].missed && S.ears[i].power > World::least())
					world.push(S.ears[i].dest, S.source, S.ears[i].power);
			// References are given back on this thread
			S.found.clear();
			S.source = typename World::source();
		}
		m_count = 0;
	}
};
