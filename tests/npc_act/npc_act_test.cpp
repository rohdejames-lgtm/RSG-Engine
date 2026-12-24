// The phases of mt_npc_act (npc_act_core.h) on 1 to 8 threads, and pieces cut out of the engine by run.sh, against
// the old way of doing the same.
#include "npc_act_core.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <thread>
#include <vector>

typedef uint8_t u8;
typedef uint32_t u32;

#define CHECK(x) do { if (!(x)) { std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)

static const unsigned thread_counts[] = {1, 2, 3, 4, 6, 8};

// Real threads, started anew each time: the worst order the pool could come up with
struct threads_parallel
{
	mutable size_t most = 0;

	template <typename Body>
	void operator()(size_t lanes, const Body& body) const
	{
		most = std::max(most, lanes);
		std::vector<std::thread> pool;
		for (size_t i = 1; i < lanes; ++i)
			pool.emplace_back([&body, i] { body(i); });
		body(0);
		for (std::thread& t : pool)
			t.join();
	}
};

static void test_share()
{
	for (unsigned threads : {0u, 1u, 2u, 3u, 4u, 6u, 8u, 32u})
		for (size_t count : {0, 1, 2, 7, 200})
		{
			threads_parallel parallel;
			std::vector<int> done(count);
			npc_act::share(count, threads, parallel, [&done](size_t i) { ++done[i]; });
			for (int n : done)
				CHECK(n == 1);
			CHECK(parallel.most <= npc_act::threads_most);
			CHECK(threads < 2 ? parallel.most == 0 : parallel.most <= threads);
		}
}

// ---- line of fire: CAI_Stalker::can_kill_entity_from as it is without the batch
struct hit
{
	const int* m_entity;
	float m_pick_distance;
};

struct old_stalker
{
	bool m_can_kill_enemy = false, m_can_kill_member = false;
	float m_pick_distance = 0.f;

	void can_kill_entity(const hit& h)
	{
		const bool enemy = h.m_entity && *h.m_entity, member = h.m_entity && !*h.m_entity;
		m_can_kill_enemy = m_can_kill_enemy || enemy;
		m_can_kill_member = m_can_kill_member || member;
		m_pick_distance = std::max(m_pick_distance, h.m_pick_distance);
	}

	void can_kill_entity_from(const hit* hits)
	{
		m_pick_distance = 0.f;
		can_kill_entity(hits[0]);
		if (m_can_kill_member && m_can_kill_enemy)
			return;
		can_kill_entity(hits[1]);
		if (m_can_kill_member && m_can_kill_enemy)
			return;
		can_kill_entity(hits[2]);
		if (m_can_kill_member)
			return;
		bool can_kill_enemy = m_can_kill_enemy;
		can_kill_entity(hits[3]);
		m_can_kill_enemy = can_kill_enemy;
		if (m_can_kill_member)
			return;
		can_kill_entity(hits[4]);
		m_can_kill_enemy = can_kill_enemy;
	}
};

static void test_fire_line()
{
	const int friend_ = 0, enemy = 1;
	const int* const who[3] = {nullptr, &friend_, &enemy};
	// Every combination of what five rays can meet, with distances in every order
	std::mt19937 random(1);
	for (int code = 0; code < 243; ++code)
		for (int round = 0; round < 50; ++round)
		{
			hit hits[npc_act::fire_rays];
			for (int i = 0, c = code; i < npc_act::fire_rays; ++i, c /= 3)
				hits[i] = {who[c % 3], float(random() % 60)};
			old_stalker old;
			old.can_kill_entity_from(hits);
			const npc_act::fire_answer answer = npc_act::fire_line(hits, [](const int* e) { return *e != 0; });
			CHECK(answer.enemy == old.m_can_kill_enemy);
			CHECK(answer.member == old.m_can_kill_member);
			CHECK(answer.distance == old.m_pick_distance);
		}
}

// ---- cut out of Feel_Vision.h: feel_vision_get and feel_vision_sees
struct CObject
{
	bool destroy;
	bool getDestroy() const { return destroy; }
};
struct xrSRWLock {};
struct xrSRWLockGuard { xrSRWLockGuard(xrSRWLock*, bool) {} };
template <typename T> struct xr_vector : std::vector<T> { void clear_and_free() { this->clear(); this->shrink_to_fit(); } };
static bool positive(float a) { return a >= 1e-6f; }
static void Msg(const char*) {}
struct Vision
{
	xrSRWLock lock_visible, lock_result;
	struct feel_visible_Item { CObject* O; float fuzzy; };
	xr_vector<feel_visible_Item> feel_visible;
#include "vision_part.h"
};

static void test_vision()
{
	std::mt19937 random(2);
	std::vector<CObject> objects(12);
	for (int round = 0; round < 20000; ++round)
	{
		for (CObject& o : objects)
			o.destroy = random() % 6 == 0;
		Vision vision;
		for (unsigned n = random() % 10; n; --n)
			vision.feel_visible.push_back({random() % 9 ? &objects[random() % 12] : nullptr, float(int(random() % 5) - 2)});
		xr_vector<CObject*> list;
		vision.feel_vision_get(list);
		for (size_t i = 0; i <= objects.size(); ++i)
		{
			const CObject* const o = i < objects.size() ? &objects[i] : nullptr;
			CHECK(vision.feel_vision_sees(o) == (std::find(list.begin(), list.end(), o) != list.end()));
		}
	}
}

// ---- cut out of step_manager.cpp: step_due
struct SStepParam { struct { float time, power; } step[4]; u8 cycles; };
struct SStepInfo { SStepParam params; struct { bool handled; u8 cycle; } activity[4]; u8 cur_cycle; bool disable; };
struct CBlend { float timeTotal, speed; };
struct { u32 dwTimeGlobal; } Device;
struct CStepManager
{
	u8 m_legs_count;
	SStepInfo m_step_info;
	CBlend* m_blend;
	u32 m_time_anim_started;
	float get_blend_time() const { return m_blend->timeTotal / m_blend->speed; }
	bool step_due() const;

	// The loop of update(): does it get as far as asking for the material?
	bool asks_for_material()
	{
		if (m_step_info.disable) return false;
		if (!m_blend) return false;
		SStepParam& step = m_step_info.params;
		u32 cur_time = Device.dwTimeGlobal;
		float cycle_anim_time = get_blend_time() / step.cycles;
		for (u32 i = 0; i < m_legs_count; i++)
		{
			if (m_step_info.activity[i].handled && (m_step_info.activity[i].cycle == m_step_info.cur_cycle))
				continue;
			u32 offset_time = m_time_anim_started + u32(
				1000 * (cycle_anim_time * (m_step_info.cur_cycle - 1) + cycle_anim_time * step.step[i].time));
			if (offset_time <= cur_time)
				return true;
		}
		return false;
	}
};
#include "step_part.h"

static void test_steps()
{
	std::mt19937 random(3);
	int due = 0;
	for (int round = 0; round < 200000; ++round)
	{
		CBlend blend = {0.2f + random() % 100 / 50.f, 0.5f + random() % 10 / 10.f};
		CStepManager m = {};
		m.m_legs_count = random() % 2 ? 2 : 4;
		m.m_blend = random() % 20 ? &blend : nullptr;
		m.m_time_anim_started = random() % 5000;
		m.m_step_info.disable = random() % 20 == 0;
		m.m_step_info.params.cycles = u8(1 + random() % 3);
		m.m_step_info.cur_cycle = u8(1 + random() % m.m_step_info.params.cycles);
		for (int i = 0; i < 4; ++i)
		{
			m.m_step_info.params.step[i].time = random() % 100 / 100.f;
			m.m_step_info.activity[i].handled = random() % 2 != 0;
			m.m_step_info.activity[i].cycle = u8(1 + random() % 3);
		}
		Device.dwTimeGlobal = m.m_time_anim_started + random() % 2500;
		CHECK(m.step_due() == m.asks_for_material());
		due += m.step_due();
	}
	CHECK(due > 20000 && due < 180000);
}

// ---- the phases, with NPCs that chase and aim at each other
struct npc
{
	float x = 0, z = 0; // others read it while they look
	float yaw = 0; // the body matrix: others read it too
	float target_yaw = 0;
	float seen = 0; // what the first phase found
	int target = -1;
	bool alive = true, random_look = false, moved = false;
};

struct model
{
	std::vector<npc> npcs;
	std::mt19937 shared_random{7}; // like ::Random, main thread only
	std::vector<float> log; // like sounds and script calls: order matters
	bool with_targets = true;

	static float mix(float a, float b) { return std::sin(a * 1.7f + b * 0.3f) * 3.f + a * .5f; }

	void ahead(size_t i, const std::vector<npc>& world)
	{
		float sum = 0;
		for (const npc& other : world)
			sum += std::exp(-std::fabs(other.x - world[i].x)) * other.yaw;
		npcs[i].seen = sum;
	}

	void move(size_t i)
	{
		npc& n = npcs[i];
		n.moved = n.alive;
		if (!n.alive)
			return;
		// Collides with those before it in the list where they are now
		const npc& other = npcs[(i * 7 + 3) % npcs.size()];
		n.x = mix(n.x + n.seen * .1f, other.x);
		n.z = mix(n.z, other.z);
		log.push_back(n.x);
		const unsigned r = shared_random();
		if (r % 50 == 0)
			npcs[r / 50 % npcs.size()].alive = false; // shot, before or after its own turn
		if (r % 50 == 1)
			n.target = int(r / 50 % npcs.size());
	}

	float aim(const npc& n, const std::vector<npc>& world) const
	{
		if (n.target < 0 || !with_targets)
			return n.yaw + .1f;
		const npc& t = world[size_t(n.target)];
		return std::atan2(t.x + std::cos(t.yaw) - n.x, t.z + std::sin(t.yaw) - n.z);
	}

	void commit(size_t i, bool looked)
	{
		npc& n = npcs[i];
		if (!n.moved || !n.alive)
			return;
		if (!looked)
			n.target_yaw = aim(n, npcs) + float(shared_random() % 100) * .01f;
		n.yaw = n.target_yaw;
		log.push_back(n.yaw);
	}

	bool on_worker(size_t i) const { return npcs[i].moved && npcs[i].alive && !npcs[i].random_look; }
};

// The engine's order of phases, in place, without copies
struct phased
{
	model& m;
	size_t ahead_begin() { return m.npcs.size(); }
	void ahead(size_t i)
	{
		// In place: only "seen" is written, and nobody reads that of another
		float sum = 0;
		for (const npc& other : m.npcs)
			sum += std::exp(-std::fabs(other.x - m.npcs[i].x)) * other.yaw;
		m.npcs[i].seen = sum;
	}
	void ahead_end() {}
	void move(size_t i) { m.move(i); }
	bool look_begin(size_t i) { return m.on_worker(i); }
	void look(size_t i) { m.npcs[i].target_yaw = m.aim(m.npcs[i], m.npcs); }
	void look_end() {}
	void commit(size_t i, bool looked) { m.commit(i, looked); }
};

// What it has to mean: every parallel phase reads a copy from its start
static void by_the_book(model& m)
{
	const std::vector<npc> start = m.npcs;
	for (size_t i = 0; i < m.npcs.size(); ++i)
		m.ahead(i, start);
	for (size_t i = 0; i < m.npcs.size(); ++i)
		m.move(i);
	const std::vector<npc> stands = m.npcs;
	std::vector<char> looked(m.npcs.size());
	for (size_t i = 0; i < m.npcs.size(); ++i)
		if ((looked[i] = m.on_worker(i)))
			m.npcs[i].target_yaw = m.aim(stands[i], stands);
	for (size_t i = 0; i < m.npcs.size(); ++i)
		m.commit(i, looked[i] != 0);
}

static bool same(const model& a, const model& b)
{
	if (a.log.size() != b.log.size() || std::memcmp(a.log.data(), b.log.data(), a.log.size() * sizeof(float)))
		return false;
	for (size_t i = 0; i < a.npcs.size(); ++i)
	{
		const npc &p = a.npcs[i], &q = b.npcs[i];
		if (std::memcmp(&p.x, &q.x, 5 * sizeof(float)) || p.target != q.target || p.alive != q.alive)
			return false;
	}
	return true;
}

static model make(unsigned seed, size_t count)
{
	std::mt19937 random(seed);
	model m;
	m.npcs.resize(count);
	for (npc& n : m.npcs)
	{
		n.x = float(random() % 1000) * .1f;
		n.z = float(random() % 1000) * .1f;
		n.target = int(random() % (count + 1)) - 1;
		n.random_look = random() % 10 == 0;
	}
	m.shared_random.seed(seed);
	return m;
}

static void test_phases(int rounds)
{
	threads_parallel parallel;
	for (int round = 0; round < rounds; ++round)
	{
		const size_t count = size_t(1 + (round * 37) % 60);
		const model start = make(unsigned(round), count);
		model book = start;
		for (int f = 0; f < 6; ++f)
			by_the_book(book);
		for (unsigned threads : thread_counts)
		{
			model m = start;
			std::vector<unsigned char> flags(count);
			phased world = {m};
			for (int f = 0; f < 6; ++f)
				npc_act::frame(world, count, flags.data(), threads, parallel);
			CHECK(same(m, book));
		}
	}

	// Nobody aims at anybody, no random looks, nothing seen ahead: the phases are the old update, NPC by NPC
	for (int round = 0; round < rounds; ++round)
	{
		const size_t count = size_t(1 + (round * 31) % 60);
		model old = make(unsigned(round), count);
		old.with_targets = false;
		for (npc& n : old.npcs)
			n.random_look = false;
		model now = old;
		std::vector<unsigned char> flags(count);
		phased world = {now};
		npc_act::frame(world, count, flags.data(), 8, parallel);
		for (size_t i = 0; i < count; ++i)
			old.npcs[i].seen = now.npcs[i].seen;
		for (size_t i = 0; i < count; ++i)
		{
			old.move(i);
			npc& n = old.npcs[i];
			n.target_yaw = n.moved && n.alive ? old.aim(n, old.npcs) : n.target_yaw;
			old.commit(i, true);
		}
		for (size_t i = 0; i < count; ++i)
		{
			CHECK(old.npcs[i].x == now.npcs[i].x && old.npcs[i].z == now.npcs[i].z);
			// One shot after its turn has turned in the old order and not in the new one
			if (old.npcs[i].alive)
				CHECK(old.npcs[i].yaw == now.npcs[i].yaw);
		}
	}
}

int main(int argc, char**)
{
	test_share();
	test_fire_line();
	test_vision();
	test_steps();
	test_phases(argc > 1 ? 40 : 200);
	std::puts("npc_act: ok");
}
