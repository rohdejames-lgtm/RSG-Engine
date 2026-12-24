#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <string>

#define CHECK(x) do { if (!(x)) { std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)
typedef unsigned int u32;
typedef unsigned short u16;
typedef u32 xr_object_id;
typedef const char* LPCSTR;
const u16 BI_NONE = u16(-1);

struct Fvector
{
	float x = 0, y = 0, z = 0;
	Fvector& set(float a, float b, float c) { x = a; y = b; z = c; return *this; }
	Fvector& add(const Fvector& a, const Fvector& b) { return set(a.x + b.x, a.y + b.y, a.z + b.z); }
	float distance_to(const Fvector& v) const { return std::sqrt((x - v.x) * (x - v.x) + (y - v.y) * (y - v.y) + (z - v.z) * (z - v.z)); }
};
struct Fvector2 { float x = 0, y = 0; };
struct shared_str
{
	std::string s;
	shared_str& operator=(LPCSTR t) { s = t ? t : ""; return *this; }
	LPCSTR c_str() const { return s.c_str(); }
};

// The game as far as the functions look at it
struct CObject { bool visual = true; void* Visual() const { return visual ? (void*)this : nullptr; } };
struct CScriptGameObject
{
	CObject o;
	Fvector place;
	CScriptGameObject* parent = nullptr;
	bool bone = true;
	CObject& object() { return o; }
	u16 bone_id(LPCSTR, bool) { return bone ? 1 : BI_NONE; }
	Fvector bone_position(u16, bool) { return Fvector(place).set(place.x, place.y + 1.7f, place.z); }
	Fvector Center() { return place; }
	CScriptGameObject* Parent() const { return parent; }
};
struct CActor { Fvector place; const Fvector& Position() const { return place; } };
struct registry { std::map<u32, int*> all; int* object(u32 id, bool) const { auto i = all.find(id); return i == all.end() ? nullptr : i->second; } };
struct CALifeSimulator { registry r; const registry& objects() const { return r; } };
static std::map<u32, CScriptGameObject> online;
static CActor player, *player_ptr = &player;
static CALifeSimulator simulator, *simulator_ptr = &simulator;
static CActor* Actor() { return player_ptr; }
struct space { const CALifeSimulator* get_alife() const { return simulator_ptr; } };
static space& ai() { static space s; return s; }
static CScriptGameObject* get_object_by_id(xr_object_id id) { auto i = online.find(id); return i == online.end() ? nullptr : &i->second; }
static Fvector2 world2ui(const Fvector& p) // the camera looks along z, a quarter of the world is on the screen
{
	Fvector2 r;
	const float side = p.x - player.place.x, depth = p.z - player.place.z;
	if (depth <= 0.f || std::fabs(side) > depth) { r.x = -9999.f; return r; }
	r.x = 512.f + 512.f * side / depth;
	r.y = 384.f;
	return r;
}
#include "point.inc"

struct dialog_data
{
	u32 m_sleep_updates = 77;
	xr_object_id m_sleep_id = 0;
	shared_str m_sleep_bone;
	Fvector m_sleep_adjust;
	float m_sleep_nearest = 7, m_sleep_farthest = 7;
};
namespace now
{
struct CUIDialogWndEx : dialog_data
{
	CUIDialogWndEx();
	void sleep_offscreen(xr_object_id id, LPCSTR bone, const Fvector& adjust, u32 updates);
	void sleep_far(xr_object_id id, LPCSTR bone, const Fvector& adjust, u32 updates, float nearest, float farthest);
	bool sleeps_offscreen();
};
#include "now.inc"
}
namespace before
{
struct CUIDialogWndEx : dialog_data
{
	CUIDialogWndEx();
	void sleep_offscreen(xr_object_id id, LPCSTR bone, const Fvector& adjust, u32 updates);
	bool sleeps_offscreen();
};
#include "before.inc"
}

int main()
{
	std::mt19937 g(1);
	const auto random = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(g); };
	static int server_object;
	now::CUIDialogWndEx far;
	CHECK(!far.sleeps_offscreen()); // a new dialog is awake
	unsigned slept = 0, woke = 0, off = 0;
	for (int round = 0; round < 20000; ++round)
	{
		const u32 id = g() % 4 + 1;
		online.clear();
		simulator.r.all.clear();
		CScriptGameObject& o = online[id];
		o.place.set(random(-6, 6), 0, random(-2, 14));
		simulator.r.all[id] = &server_object;
		player.place.set(0, 0, 0);
		player_ptr = &player;
		simulator_ptr = &simulator;
		const char* bone = g() % 2 ? "bip01_head" : "";
		Fvector adjust;
		adjust.set(0, random(0, 0.4f), 0);
		const float nearest = random(2, 4), farthest = random(8, 12);
		const u32 updates = g() % 20;

		// Both ways to sleep, and the old one, for the same marker
		now::CUIDialogWndEx a;
		before::CUIDialogWndEx b;
		a.sleep_offscreen(id, bone, adjust, updates);
		b.sleep_offscreen(id, bone, adjust, updates);
		far.sleep_far(id, bone, adjust, updates, nearest, farthest);
		u32 left = updates;
		for (int frame = 0; frame < 25; ++frame)
		{
			o.place.set(o.place.x + random(-0.2f, 0.2f), 0, o.place.z + random(-0.2f, 0.2f));
			player.place.x += random(-0.1f, 0.1f);
			const unsigned event = g() % 400;
			CScriptGameObject other;
			if (event == 0) o.parent = &other;
			if (event == 1) simulator.r.all.clear();
			if (event == 2) o.bone = false;
			if (event == 3) o.o.visual = false;
			if (event == 4) player_ptr = nullptr;
			if (event == 5) simulator_ptr = nullptr;
			if (event == 6) { online.clear(); }
			const bool x = a.sleeps_offscreen();
			CHECK(x == b.sleeps_offscreen());
			off += x;

			bool sleeps = left && !online.empty();
			if (sleeps)
			{
				const bool with_bone = *bone;
				Fvector p = o.place;
				p.y += with_bone ? 1.7f : 0.f;
				p.y += adjust.y;
				const float depth = p.z - player.place.z, side = p.x - player.place.x;
				const float distance = player.place.distance_to(p);
				sleeps = !(with_bone && (!o.bone || !o.o.visual)) && depth > 0 && std::fabs(side) <= depth && !o.parent && player_ptr && simulator_ptr
					&& !simulator.r.all.empty() && distance > nearest && distance <= farthest;
			}
			const bool y = far.sleeps_offscreen();
			CHECK(y == sleeps);
			left = sleeps ? left - 1 : 0; // once awake, it stays awake until it is told again
			slept += y;
			woke += !y;
			if (online.empty()) break;
			o.parent = nullptr;
		}
		player_ptr = &player;
	}
	// Told to sleep off the screen again, it forgets the distances
	far.sleep_far(1, "", Fvector(), 5, 1, 2);
	far.sleep_offscreen(1, "", Fvector(), 5);
	CHECK(far.m_sleep_farthest == 0.f);
	CHECK(slept > 20000 && woke > 20000 && off > 20000);
	std::printf("hud_marker: far away %u updates left out, %u made; off the screen %u left out, as before\n", slept, woke, off);
}
