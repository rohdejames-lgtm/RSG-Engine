// The SoundEvent functions of IGame_Level (real code) with mt_hearing off and on: same events, same order, same loudness
// to the last bit, same use of the random numbers.
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <random>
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
#define STYPE_REACTTOSOUND 1
static bool _valid(float) { return true; }
static float _min(float a, float b) { return a < b ? a : b; }
static void clamp(float& v, float a, float b) { if (v < a) v = a; else if (v > b) v = b; }
static DWORD GetCurrentThreadId() { static std::atomic<DWORD> next{1}; thread_local DWORD id = next++; return id; }

static std::mt19937 Random;
static size_t s_draws;
struct Fvector
{
	float x, y, z;
	void add(const Fvector& o) { x += o.x; y += o.y; z += o.z; }
	void mul(float f) { x *= f; y *= f; z *= f; }
	float distance_to(const Fvector& o) const { return std::sqrt((x-o.x)*(x-o.x) + (y-o.y)*(y-o.y) + (z-o.z)*(z-o.z)); }
	void random_dir() { ++s_draws; x = Random() % 2001 / 1000.f - 1; y = Random() % 2001 / 1000.f - 1; z = 0.5f; }
};
static bool _valid(const Fvector&) { return true; }

template <typename F> void xr_parallel_for(size_t begin, size_t end, F body)
{
	std::atomic<size_t> next{begin};
	auto work = [&] { for (size_t i; (i = next++) < end;) body(i); };
	std::thread a(work), b(work);
	work();
	a.join(); b.join();
}

struct CObject { bool destroyed = false; bool getDestroy() const { return destroyed; } };
namespace Feel { struct Sound
{
	int id;
	void feel_sound_new(CObject* who, int type, int user, const Fvector& at, float power);
}; }
struct Fsphere { Fvector P; };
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
			if (std::fabs(P.x - c.x) <= s.x && std::fabs(P.y - c.y) <= s.y && std::fabs(P.z - c.z) <= s.z) R.push_back(it);
		}
	}
} the_space, *g_SpatialSpace = &the_space;

struct CSound_params { Fvector position; float volume, max_ai_distance; };
struct emitter { CSound_params params; bool flat; const CSound_params* get_params() { return &params; } bool is_2D() { return flat; } };
struct sound_file { const char* file_name() { return ""; } };
struct sound_data { emitter* feedback; CObject* g_object; int g_type, g_userdata; sound_file* handle; };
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
} the_sound, *Sound = &the_sound;
struct { Fvector vCameraPosition{1, 2, 3}; } Device;
static bool g_bLoaded = true;

#include "hearing_batch.h"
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
	void SoundEvent_Collect();
	void SoundEvent_Collected();
};
#include "level_part.h"
IGame_Level::IGame_Level() : m_hearing(new hearing_state) {}
IGame_Level::~IGame_Level() { delete m_hearing; }

struct heard { int id, type; u32 power; };
static std::vector<heard> s_heard;
void Feel::Sound::feel_sound_new(CObject*, int type, int, const Fvector&, float power)
{
	heard h{id, type, 0}; memcpy(&h.power, &power, 4); s_heard.push_back(h);
}

int main(int argc, char**)
{
	std::mt19937 random(21);
	IGame_Level level;
	size_t events = 0;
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
			sounds.push_back(std::make_shared<sound_data>(sound_data{random() % 15 ? &emitters[i] : nullptr, random() % 15 ? nullptr : &gone, int(i), 0, &file}));
			ranges.push_back(float(random() % 700));
			if (random() % 10 == 0) { sounds.push_back(sounds.back()); ranges.push_back(20.f); } // the same sound twice
		}
		std::vector<heard> result[2];
		size_t draws[2]; u32 next[2];
		const auto objects_before = [&] { std::vector<CObject*> v; for (auto& s : sounds) v.push_back(s->g_object); return v; }();
		for (int on = 0; on < 2; ++on)
		{
			g_mt_hearing = on;
			for (size_t i = 0; i < sounds.size(); ++i) sounds[i]->g_object = objects_before[i];
			Random.seed(frame); s_draws = 0; s_heard.clear();
			level.SoundEvent_Collect();
			for (size_t i = 0; i < sounds.size(); ++i) level.SoundEvent_Register(sounds[i], ranges[i]);
			if (on && frame % 50 == 0)
			{
				// another thread is not collected
				const size_t before = level.snd_Events.size();
				if (!sounds.empty()) std::thread([&] { level.SoundEvent_Register(sounds[0], 0.f); }).join();
				level.snd_Events.resize(before);
				Random.seed(frame); s_draws = 0;
			}
			level.SoundEvent_Collected();
			level.SoundEvent_Dispatch();
			CHECK(level.snd_Events.empty());
			result[on] = s_heard; draws[on] = s_draws; next[on] = Random();
		}
		CHECK(result[0].size() == result[1].size() && draws[0] == draws[1] && next[0] == next[1]);
		CHECK(!result[0].size() || !memcmp(result[0].data(), result[1].data(), result[0].size() * sizeof(heard)));
		for (auto& s : sounds) CHECK(s.use_count() <= 2);
		for (auto& s : the_space.all) CHECK(s.use_count() == 1);
		events += result[0].size();
	}
	CHECK(events > 1000);
	printf("sounds: %zu events equal\n", events);
}
