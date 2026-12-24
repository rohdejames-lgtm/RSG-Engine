// The SoundEvent functions of IGame_Level (real code) with mt_hearing 0 to 3, on 1, 2, 3, 4, 6 and 8 threads: same
// events, same order, same loudness to the last bit, same use of the random numbers, and the facts a listener gets with
// its sound are the ones it would work out at that moment.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <random>
#include <set>
#include <thread>
#include <vector>

#define CHECK(x) do { if (!(x)) { printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); fflush(stdout); _Exit(1); } } while (0)

typedef uint32_t u32; typedef int BOOL; typedef uint32_t DWORD;
template <typename T> struct xr_vector : std::vector<T>
{
	using std::vector<T>::vector;
	void clear_not_free() { this->erase(this->begin(), this->end()); }
};
#define PROF_EVENT(...)
#define PROF_CAT(x)
#define VERIFY(x)
#define VERIFY2(x, y)
#define ENGINE_API
#define EPS_S 0.0000001f
#define EPS_L 0.001f
#define STYPE_REACTTOSOUND 1
static bool _valid(float) { return true; }
static float _max(float a, float b) { return a > b ? a : b; }
static float _min(float a, float b) { return a < b ? a : b; }
static void clamp(float& v, float a, float b) { if (v < a) v = a; else if (v > b) v = b; }
static DWORD GetCurrentThreadId() { static std::atomic<DWORD> next{1}; thread_local DWORD id = next++; return id; }

struct CRandom : std::mt19937 {};
static CRandom Random;
static size_t s_draws;
struct Fvector
{
	float x, y, z;
	void set(float a, float b, float c) { x = a; y = b; z = c; }
	void add(const Fvector& o) { x += o.x; y += o.y; z += o.z; }
	void add(float f) { x += f; y += f; z += f; }
	void mul(float f) { x *= f; y *= f; z *= f; }
	float distance_to(const Fvector& o) const { return std::sqrt((x-o.x)*(x-o.x) + (y-o.y)*(y-o.y) + (z-o.z)*(z-o.z)); }
	void random_dir(CRandom& R = Random)
	{
		if (&R == &Random) ++s_draws;
		x = R() % 2001 / 1000.f - 1; y = R() % 2001 / 1000.f - 1; z = 0.5f;
	}
};
struct Fbox // _fbox.h
{
	Fvector min, max;
	void set(float a, float b, float c, float d, float e, float f) { min.set(a, b, c); max.set(d, e, f); }
	void invalidate() { set(1e30f, 1e30f, 1e30f, -1e30f, -1e30f, -1e30f); }
	void setb(const Fvector& c, const Fvector& s) { set(c.x - s.x, c.y - s.y, c.z - s.z, c.x + s.x, c.y + s.y, c.z + s.z); }
	void getcenter(Fvector& C) const { C.set((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f, (min.z + max.z) * 0.5f); }
	void merge(const Fbox& b)
	{
		set(_min(min.x, b.min.x), _min(min.y, b.min.y), _min(min.z, b.min.z), _max(max.x, b.max.x), _max(max.y, b.max.y), _max(max.z, b.max.z));
	}
	bool intersect(const Fbox& b)
	{
		return !(max.x < b.min.x || max.y < b.min.y || max.z < b.min.z || min.x > b.max.x || min.y > b.max.y || min.z > b.max.z);
	}
};
static bool _valid(const Fvector&) { return true; }

static size_t s_most_at_once;
template <typename F> void xr_parallel_for(size_t begin, size_t end, F body)
{
	if (end - begin > s_most_at_once) s_most_at_once = end - begin;
	std::atomic<size_t> next{begin};
	auto work = [&] { for (size_t i; (i = next++) < end;) body(i); };
	std::vector<std::thread> others;
	for (size_t i = begin + 1; i < end; ++i) others.emplace_back(work);
	work();
	for (auto& t : others) t.join();
}
// The task begins at once, later, or only when somebody waits for it
struct xr_task_group
{
	std::vector<std::thread> threads;
	std::vector<std::function<void()>> late;
	static int s_how, s_waited;
	template <typename F> void run(const F& f)
	{
		if (s_how == 2) late.push_back(f);
		else threads.emplace_back([f, how = s_how] { if (how == 1) std::this_thread::sleep_for(std::chrono::microseconds(300)); f(); });
	}
	void wait() { ++s_waited; for (auto& f : late) f(); late.clear(); for (auto& t : threads) t.join(); threads.clear(); }
	~xr_task_group() { wait(); }
};
int xr_task_group::s_how, xr_task_group::s_waited;
static std::atomic<unsigned> s_threads{3};
namespace CPU { unsigned ParallelThreads(unsigned most) { const unsigned n = s_threads; return n < most ? n : most; } }

typedef std::shared_ptr<int> voice_ptr;
struct CObject { bool destroyed = false; bool getDestroy() const { return destroyed; } };
namespace Feel
{
	struct sound_facts
	{
		const CObject* who; const void* p[3]; int v[8]; unsigned state; unsigned order = 0, now = 0, turn = 0; int type = 0; float power = 0;
		sound_facts() : who(0), state(0) { p[0] = p[1] = p[2] = 0; for (int& i : v) i = 0; }
	};
	struct sound_given { const CObject* who; int type; float power; bool plain; const int* voice; sound_facts* facts; };
	struct Sound
	{
		int id;
		// all sounds of this listener at once, in the order they arrive afterwards
		unsigned expected = 0, given = 0; std::atomic<int> inside{0};
		void feel_sound_judge(const sound_given* sounds, size_t count, unsigned turn)
		{
			CHECK(!inside.fetch_add(1) && !expected && count);
			for (size_t i = 0; i < count; ++i) CHECK(sounds[i].plain && (!sounds[i].voice || *sounds[i].voice == sounds[i].type));
			for (size_t i = 0; i < count; ++i)
			{
				CHECK(!sounds[i].facts->who && !sounds[i].facts->turn);
				sound_facts& F = *sounds[i].facts;
				F.order = expected++; F.turn = turn; F.type = sounds[i].type; F.power = sounds[i].power; F.who = sounds[i].who;
			}
			--inside;
		}
		// "as judged": some of the listeners take most of their sounds, the others none
		bool feel_sound_take(CObject* who, int type, const voice_ptr& user, const Fvector& at, float power, const sound_facts& facts)
		{
			CHECK(facts.who == who && facts.now && facts.order == given && facts.type == type && facts.power == power && facts.turn);
			CHECK(facts.now >= facts.turn && (facts.now == facts.turn) == (doubts == doubts_before));
			if (id % 3 == 0 || type % 4 == 0) return false;
			++judged; ++taken; ++given;
			feel_sound_new(who, type, user, at, power);
			return true;
		}
		static bool quiet(int id, const CObject* who, int type, float power) { return id % 4 != 1 && power < 0.4f && (type % 3 || !who); }
		bool feel_sound_misses(const CObject* who, int type, float power, float loudest) const
		{
			CHECK(loudest == loudest_expected && power <= loudest);
			if (!quiet(id, who, type, power)) return false;
			std::lock_guard<std::mutex> guard(missed_lock);
			missed.insert({id, type});
			return true;
		}
		static size_t taken; static float loudest_expected;
		static std::set<std::pair<int, int>> missed; static std::mutex missed_lock;
		void feel_sound_new(CObject* who, int type, const voice_ptr& user, const Fvector& at, float power);
		// a listener without facts leaves them empty
		void feel_sound_facts(const CObject* who, sound_facts& facts, const sound_facts* same_pair) const
		{
			if (id % 5 == 0 || !who) return;
			if (same_pair) { CHECK(same_pair->who == who); facts = *same_pair; ++facts.state; return; }
			facts.who = who; facts.p[0] = this; facts.v[0] = id * 7; facts.v[7] = int(size_t(who) % 1000);
		}
		bool feel_sound_judged(CObject* who, int type, const voice_ptr& user, const Fvector& at, float power, const sound_facts& facts)
		{
			++judged;
			if (facts.now)
			{
				CHECK(facts.who == who && facts.order == given && facts.type == type && facts.power == power && facts.turn);
				CHECK(facts.now >= facts.turn && (facts.now == facts.turn) == (doubts == doubts_before));
				++given;
				feel_sound_new(who, type, user, at, power);
				const bool doubt = (id + type) % 17 == 0;
				doubts += doubt;
				return doubt;
			}
			if (id % 5 == 0 || !who) CHECK(!facts.who);
			else CHECK(facts.who == who && facts.p[0] == this && facts.v[0] == id * 7 && facts.v[7] == int(size_t(who) % 1000));
			feel_sound_new(who, type, user, at, power);
			return true;
		}
		static size_t judged, doubts, doubts_before;
	};
	std::set<std::pair<int, int>> Sound::missed; std::mutex Sound::missed_lock;
	size_t Sound::taken; float Sound::loudest_expected;
	size_t Sound::judged, Sound::doubts, Sound::doubts_before;
}
struct Fsphere { Fvector P; float R = 0; };
struct ISpatial
{
	struct { Fsphere sphere; } spatial;
	Feel::Sound* ear; CObject* object;
	Feel::Sound* dcast_FeelSound() const { return ear; }
	CObject* dcast_CObject() const { return object; }
};
typedef std::shared_ptr<ISpatial> ISpatialShared;
struct spatial_db
{
	std::vector<ISpatialShared> all;
	bool tree = true;
	void q_box(xr_vector<ISpatialShared>& R, u32, u32, const Fvector& c, const Fvector& s)
	{
		if (!tree) return;
		R.clear();
		for (auto& it : all)
		{
			const Fvector& P = it->spatial.sphere.P;
			const float r = it->spatial.sphere.R;
			if (P.x + r >= c.x - s.x && P.y + r >= c.y - s.y && P.z + r >= c.z - s.z &&
				P.x - r <= c.x + s.x && P.y - r <= c.y + s.y && P.z - r <= c.z + s.z) R.push_back(it);
		}
	}
} the_space, *g_SpatialSpace = &the_space;

struct CSound_params { Fvector position; float volume, max_ai_distance; };
struct emitter { CSound_params params; bool flat; const CSound_params* get_params() { return &params; } bool is_2D() { return flat; } };
struct sound_file { const char* file_name() { return ""; } };
struct sound_data { emitter* feedback; CObject* g_object; int g_type; voice_ptr g_userdata; sound_file* handle; };
typedef std::shared_ptr<sound_data> ref_sound_data_ptr;

struct sound_system
{
	bool som = true;
	Fvector ear{3, 4, 5};
	bool has_occluders() { return som; }
	float get_occlusion_ray(const Fvector& a, const Fvector& b)
	{
		const float v = std::fabs(std::sin(a.x * 12.9898f + b.x * 78.233f + b.y * 3.7f + a.z));
		return v < 0.2f ? 0.f : v;
	}
	float get_occlusion_to(const Fvector& hear, const Fvector& snd)
	{
		if (!som) return 1.f;
		Fvector pos; pos.random_dir(); pos.mul(0.2f); pos.add(snd);
		return get_occlusion_ray(hear, pos);
	}
	const Fvector& listener_position() { return ear; }
	std::function<void()> results; // what the sound task found out
	void update_results(bool) { if (results) { const auto all = std::move(results); results = nullptr; all(); } }
} the_sound, *Sound = &the_sound;
// The Lua state is lent around each parallel loop and always taken back
struct lent_state
{
	int now = 0, times = 0;
	explicit operator bool() const { return true; }
	void operator()(bool begin)
	{
		now += begin ? 1 : -1;
		times += begin;
		if (now < 0 || now > 1)
			puts("the Lua state was lent twice or taken back twice"), exit(1);
	}
};
struct { Fvector vCameraPosition{1, 2, 3}; lent_state LuaGCBeside; } Device;
static bool g_bLoaded = true;

#include "hearing_batch.h"
#include "hearing_ahead.h"
#include "hearing_judge.h"
struct IGame_Level
{
	struct _esound_delegate { Feel::Sound* dest; ref_sound_data_ptr source; float power; };
	xr_vector<ISpatialShared> snd_ER;
	xr_vector<_esound_delegate> snd_Events;
	struct hearing_state;
	hearing_state* m_hearing;
	IGame_Level(); ~IGame_Level();
	void SoundEvent_Register(ref_sound_data_ptr S, float range);
	void SoundEvent_Dispatch();
	void SoundEvent_BeforeJudging() { Feel::Sound::doubts_before = Feel::Sound::doubts; }
	void SoundEvent_Collect();
	void SoundEvent_Collected();
	void SoundEvent_Ahead();
	void hearing_ahead_work();
};
#include "level_part.h"
IGame_Level::IGame_Level() : m_hearing(new hearing_state) {}
IGame_Level::~IGame_Level() { delete m_hearing; }

struct heard { int id, type; u32 power; };
static std::vector<heard> s_heard;
void Feel::Sound::feel_sound_new(CObject*, int type, const voice_ptr& user, const Fvector&, float power)
{
	heard h;
	CHECK(!user || *user == type);
	h.id = id; h.type = type; memcpy(&h.power, &power, 4); s_heard.push_back(h);
}

// mt_hearing_ahead: sounds heard by a task while everybody moves, is deleted or marked for it and sounds are stopped. The
// events are those of SoundEvent_Register asked before all that (same random numbers), less what is gone afterwards
static void ahead(int frames)
{
	struct event { Feel::Sound* dest; int type; u32 power; bool operator==(const event& e) const { return dest == e.dest && type == e.type && power == e.power; } };
	std::mt19937 random(5);
	IGame_Level old, level;
	size_t events = 0, dropped = 0, here = 0, both = 0, left_out = 0;
	for (int frame = 0; frame < frames; ++frame)
	{
		std::vector<Feel::Sound> ears(random() % 220);
		std::vector<CObject> objects(ears.size() + 1);
		the_space.all.clear();
		the_space.tree = random() % 20 != 0;
		the_sound.som = random() % 4 != 0;
		for (size_t i = 0; i < ears.size(); ++i)
		{
			ears[i].id = int(i);
			auto s = std::make_shared<ISpatial>();
			s->spatial.sphere = {{float(random() % 2000) / 10, float(random() % 20), float(random() % 2000) / 10}, float(random() % 20) / 10};
			s->ear = random() % 25 ? &ears[i] : nullptr;
			s->object = &objects[i];
			objects[i].destroyed = random() % 40 == 0;
			the_space.all.push_back(s);
		}
		std::vector<emitter> emitters(random() % 12);
		std::vector<ref_sound_data_ptr> sounds;
		sound_file file;
		std::vector<float> ranges;
		for (size_t i = 0; i < emitters.size(); ++i)
		{
			emitters[i] = {{{float(random() % 200), 5, float(random() % 200)}, random() % 9 / 8.f, float(random() % 150 + 1)}, random() % 6 == 0};
			sounds.push_back(std::make_shared<sound_data>(sound_data{&emitters[i], random() % 4 ? &objects[random() % objects.size()] : nullptr, int(i), nullptr, &file}));
			ranges.push_back(float(random() % 700));
		}
		// The first ones are heard ahead, some frames all of them, some none
		const size_t first = random() % 4 == 0 ? random() % (sounds.size() + 1) : random() % 8 == 0 ? 0 : sounds.size();
		static const unsigned counts[] = {1, 2, 3, 4, 6, 8};
		s_threads = counts[frame % 6];
		g_mt_hearing = 1 + frame / 6 % 3;
		xr_task_group::s_how = random() % 3;

		const auto alive = [](const ref_sound_data_ptr& s) { return s->feedback && !(s->g_object && s->g_object->destroyed); };
		std::vector<bool> noted;
		for (auto& s : sounds) noted.push_back(alive(s));

		// The old code, before anything moves
		const int with = g_mt_hearing;
		g_mt_hearing = 0;
		Random.seed(frame);
		level.m_hearing->ahead_random.seed(frame);
		std::vector<CObject*> from;
		for (auto& s : sounds) from.push_back(s->g_object);
		for (size_t i = 0; i < first; ++i) old.SoundEvent_Register(sounds[i], ranges[i]);
		for (size_t i = 0; i < sounds.size(); ++i) sounds[i]->g_object = from[i];
		g_mt_hearing = with;

		g_mt_hearing_ahead = 1;
		const auto give = [&](size_t a, size_t b) { return [&, a, b] { for (size_t i = a; i < b; ++i) level.SoundEvent_Register(sounds[i], ranges[i]); }; };
		const size_t draws = s_draws;
		// Asked once or twice while the sound task is still at work, and again when its sounds are taken
		for (unsigned vain = random() % 3; vain; --vain)
		{
			the_sound.results = [] {};
			level.SoundEvent_Ahead();
			CHECK(level.m_hearing->ahead.empty());
		}
		the_sound.results = give(0, first);
		level.SoundEvent_Ahead();
		if (!level.m_hearing->ahead.empty())
		{
			the_sound.results = [] { CHECK(!"asked for more sounds than one start can take"); };
			level.SoundEvent_Ahead();
		}
		CHECK(level.snd_Events.empty() && s_draws == draws);

		// The start of the frame
		for (auto& s : the_space.all)
		{
			s->spatial.sphere.P.x += 7;
			s->spatial.sphere.R += 1;
			if (random() % 20 == 0) s->ear = nullptr;
			if (random() % 20 == 0) s->object->destroyed = true;
		}
		for (auto& e : emitters) e.params.position.x += 3;
		for (auto& s : sounds) if (random() % 10 == 0) s->feedback = nullptr;
		if (random() % 3 == 0) std::reverse(the_space.all.begin(), the_space.all.end());

		// The rest arrives after the start, as without the switch: the old code now
		std::vector<event> expected;
		float loudest = 0;
		for (size_t i = 0; i < sounds.size(); ++i)
			if (i < first ? noted[i] : alive(sounds[i])) loudest = _max(loudest, emitters[i].params.volume);
		Feel::Sound::loudest_expected = loudest;
		for (auto& e : old.snd_Events)
		{
			ISpatialShared of;
			for (auto& s : the_space.all) if (s->ear == e.dest) of = s;
			const bool stays = of && !of->object->destroyed && alive(e.source);
			dropped += !stays;
			if (stays) { event v; v.dest = e.dest; v.type = e.source->g_type; memcpy(&v.power, &e.power, 4); expected.push_back(v); }
		}
		old.snd_Events.clear();
		from.clear();
		for (auto& s : sounds) from.push_back(s->g_object);
		const size_t from_ahead = expected.size();
		g_mt_hearing = 0;
		Random.seed(frame + 1);
		for (size_t i = first; i < sounds.size(); ++i) old.SoundEvent_Register(sounds[i], ranges[i]);
		for (auto& e : old.snd_Events) { event v; v.dest = e.dest; v.type = e.source->g_type; memcpy(&v.power, &e.power, 4); expected.push_back(v); }
		both += from_ahead && old.snd_Events.size();
		old.snd_Events.clear();
		for (size_t i = 0; i < sounds.size(); ++i) sounds[i]->g_object = from[i];
		g_mt_hearing = frame % 40 == 39 ? 0 : with; // switched off in between

		Feel::Sound::missed.clear();
		Random.seed(frame + 1);
		const int waited = xr_task_group::s_waited;
		if (random() % 2) std::this_thread::sleep_for(std::chrono::microseconds(200));
		level.SoundEvent_Collect();
		the_sound.results = give(first, sounds.size());
		the_sound.update_results(true);
		level.SoundEvent_Collected();
		here += waited == xr_task_group::s_waited;
		std::vector<event> got;
		for (auto& e : level.snd_Events) { event v; v.dest = e.dest; v.type = e.source->g_type; memcpy(&v.power, &e.power, 4); got.push_back(v); }
		level.snd_Events.clear();
		const size_t all = expected.size();
		if (g_mt_hearing == 3)
			expected.erase(std::remove_if(expected.begin(), expected.end(), [](const event& e) { return Feel::Sound::missed.count({e.dest->id, e.type}) != 0; }), expected.end());
		else
			CHECK(Feel::Sound::missed.empty());
		if (g_mt_hearing || first == sounds.size())
		{
			if (!(expected == got)) { printf("frame %d mode %d first %zu of %zu: %zu %zu\n", frame, g_mt_hearing, first, sounds.size(), expected.size(), got.size());
				for (size_t i = 0; i < expected.size() && i < got.size(); ++i) if (!(expected[i] == got[i])) { printf("%zu: %d %d %x / %d %d %x\n", i, expected[i].dest->id, expected[i].type, expected[i].power, got[i].dest->id, got[i].type, got[i].power); break; } }
			CHECK(expected == got);
		}
		events += got.size();
		left_out += all - expected.size();
		// a task that never began lies about until somebody waits; it finds nothing to do then
		if (random() % 3 == 0) level.m_hearing->ahead_task.wait();
		CHECK(level.snd_Events.empty() && level.m_hearing->ahead.empty() && level.m_hearing->batch.empty());
		for (auto& s : sounds) CHECK(s.use_count() == 1);
		for (auto& s : the_space.all) CHECK(s.use_count() == 1);
	}
	level.m_hearing->ahead_task.wait();
	g_mt_hearing_ahead = 0;
	CHECK(events > 20u * frames && dropped > size_t(frames) && here > size_t(frames) / 20 && both > size_t(frames) / 40 && left_out > size_t(frames));
	printf("ahead: %zu events equal, %zu dropped after the start, %zu left out by mt_hearing 3, %zu frames without waiting, %zu with sounds before and after the start\n",
	       events, dropped, left_out, here, both);
}

static size_t s_judged;
int main(int argc, char**)
{
	ahead(argc > 1 ? 200 : 1500);
	std::mt19937 random(21);
	IGame_Level level;
	size_t events = 0, left_out = 0;
	for (int frame = 0; frame < (argc > 1 ? 150 : 700); ++frame)
	{
		std::vector<Feel::Sound> ears(random() % 220);
		std::vector<CObject> objects(ears.size());
		the_space.all.clear();
		for (size_t i = 0; i < ears.size(); ++i)
		{
			ears[i].id = int(i);
			objects[i].destroyed = random() % 30 == 0;
			auto s = std::make_shared<ISpatial>();
			s->spatial.sphere.P = {float(random() % 200), float(random() % 20), float(random() % 200)};
			s->ear = random() % 25 ? &ears[i] : nullptr;
			s->object = &objects[i];
			the_space.all.push_back(s);
		}
		the_space.tree = random() % 20 != 0;
		the_sound.som = random() % 4 != 0;
		CObject gone; gone.destroyed = true;
		std::vector<emitter> emitters(random() % 12);
		std::vector<ref_sound_data_ptr> sounds;
		std::vector<float> ranges;
		sound_file file;
		for (size_t i = 0; i < emitters.size(); ++i)
		{
			emitters[i] = {{{float(random() % 200), 5, float(random() % 200)}, random() % 9 / 8.f, float(random() % 150 + 1)}, random() % 6 == 0};
			CObject* from = random() % 15 == 0 ? &gone : (random() % 4 && !objects.empty() ? &objects[random() % objects.size()] : nullptr);
			sounds.push_back(std::make_shared<sound_data>(sound_data{random() % 15 ? &emitters[i] : nullptr, from, int(i), random() % 5 ? nullptr : std::make_shared<int>(int(i)), &file}));
			ranges.push_back(float(random() % 700));
			if (random() % 10 == 0) { sounds.push_back(sounds.back()); ranges.push_back(20.f); } // the same sound twice
		}
		static const unsigned counts[] = {1, 2, 3, 4, 6, 8};
		s_threads = counts[frame % 6];
		std::vector<heard> result[4];
		size_t draws[4]; u32 next[4];
		const auto objects_before = [&] { std::vector<CObject*> v; for (auto& s : sounds) v.push_back(s->g_object); return v; }();
		for (int on = 0; on < 4; ++on)
		{
			g_mt_hearing = on;
			for (size_t i = 0; i < sounds.size(); ++i) sounds[i]->g_object = objects_before[i];
			Random.seed(frame); s_draws = 0; s_heard.clear();
			level.SoundEvent_Collect();
			Feel::Sound::loudest_expected = 0;
			for (size_t i = 0; i < sounds.size(); ++i)
			{
				// a sound of an object that is gone is refused once and then belongs to nobody
				if (sounds[i]->feedback && !(sounds[i]->g_object && sounds[i]->g_object->destroyed))
					Feel::Sound::loudest_expected = _max(Feel::Sound::loudest_expected, sounds[i]->feedback->params.volume);
				level.SoundEvent_Register(sounds[i], ranges[i]);
			}
			if (on && frame % 50 == 0)
			{
				// another thread is not collected
				const size_t before = level.snd_Events.size();
				if (!sounds.empty()) std::thread([&] { level.SoundEvent_Register(sounds[0], 0.f); }).join();
				level.snd_Events.resize(before);
				Random.seed(frame); s_draws = 0;
			}
			Feel::Sound::missed.clear();
			level.SoundEvent_Collected();
			CHECK(on == 3 || Feel::Sound::missed.empty());
			const size_t judged = Feel::Sound::judged;
			const size_t waiting = level.snd_Events.size();
			level.SoundEvent_Dispatch();
			CHECK(Feel::Sound::judged - judged <= waiting && (on || Feel::Sound::judged == judged));
			if (on) s_judged += Feel::Sound::judged - judged;
			CHECK(level.snd_Events.empty());
			for (Feel::Sound& ear : ears) { CHECK(ear.expected == ear.given && (on >= 2 || !ear.given)); ear.expected = ear.given = 0; }
			result[on] = s_heard; draws[on] = s_draws; next[on] = Random();
		}
		// 3: the same without the ones a listener did not need, and never without a voice
		const size_t all = result[0].size();
		for (int on = 1; on < 4; ++on)
		{
			if (on == 3)
				result[0].erase(std::remove_if(result[0].begin(), result[0].end(), [&](const heard& h)
				{
					for (auto& s : sounds) if (s->g_type == h.type && s->g_userdata) return false;
					return Feel::Sound::missed.count({h.id, h.type}) != 0;
				}), result[0].end());
			CHECK(result[0].size() == result[on].size() && draws[0] == draws[on] && next[0] == next[on]);
			CHECK(!result[0].size() || !memcmp(result[0].data(), result[on].data(), result[0].size() * sizeof(heard)));
		}
		for (auto& s : sounds) CHECK(s.use_count() <= 2);
		for (auto& s : the_space.all) CHECK(s.use_count() == 1);
		events += all; left_out += all - result[0].size();
	}
	CHECK(Feel::Sound::doubts > 100 && events > 1000 && s_judged > 1000 && Feel::Sound::taken > 1000 && left_out > 1000 && s_most_at_once == 8);
	printf("sounds: %zu events equal, %zu taken as judged, %zu left out by mt_hearing 3\n", events, Feel::Sound::taken, left_out);
}
