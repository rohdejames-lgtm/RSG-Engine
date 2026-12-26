// enemy_answer_zones.h with the engine's own CEnemyManager::ask_script, answer_holds, zone_answer, answer_note and
// write_note (cut out by run.sh) against an engine that calls the script every time. The "script" here keeps its side of
// the deal: its answer follows from the distance and from facts it looks at once per frame, it raises the numbers when
// those changed, and it claims zones only where its rule really has them. Both engines must give the same answers and
// leave the same enemy_id in the script's tables after every single question; with a script that lies the test must fail.
// ai_enemy_between: for half of the pairs the script's answer between the zones follows rules it can tell as numbers
// (memory distance, height, range, least range, night and rain of the frame, who sees whom). With 1 the engine answers
// there too, with 2 it only compares, and a script that tells a wrong range is found out both ways.
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <thread>
#include <unordered_map>
#include <vector>

#define CHECK(x) do { if (!(x)) { printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); fflush(stdout); _Exit(1); } } while (0)
typedef uint32_t u32; typedef uint16_t u16; typedef uint8_t u8; typedef const char* LPCSTR;
template <typename K, typename V> using xr_unordered_flat_map = std::unordered_map<K, V>;
template <typename T, typename... A> static T* xr_new(A&&... a) { return new T(static_cast<A&&>(a)...); }
template <typename T> static void xr_delete(T*& p) { delete p; p = nullptr; }
#include "wide_id.h"
#include "enemy_answer_zones.h"

#include "lua_stub.h"
static char last_line[1024];
template <typename... A> static void Msg(const char* format, A... a) { snprintf(last_line, sizeof(last_line), format, a...); }
namespace luabind { template <typename T> struct functor { void (*f)(); void operator()() const { f(); } }; }

struct script_engine_stub { lua_State* state; lua_State* lua() { return state; } };
struct ai_stub { script_engine_stub engine; script_engine_stub& script_engine() { return engine; } };
static ai_stub& ai() { static ai_stub s; return s; }
struct { u32 dwFrame; } Device;
namespace ai_compare { static bool enabled = false; }
namespace ai_counters { enum { enemy_script }; struct scope { scope(int) {} }; }
namespace ALife { enum ERelationType { eRelationTypeFriend, eRelationTypeNeutral, eRelationTypeEnemy, eRelationTypeWorstEnemy, eRelationTypeDummy = -1 }; }

struct Fvector
{
	float x, y, z;
	float distance_to(const Fvector& o) const { return std::sqrt((x-o.x)*(x-o.x) + (y-o.y)*(y-o.y) + (z-o.z)*(z-o.z)); }
};
struct script_object { int id; bool CheckObjectVisibility(script_object* other); };
typedef script_object CScriptGameObject;
class CEntityAlive
{
public:
	xr_object_id id; Fvector position; u32 m_enemy_answers; mutable script_object lua;
	int relation_bias = 0; bool alive = true;
	bool g_Alive() const { return alive; }
	xr_object_id ID() const { return id; }
	const Fvector& Position() const { return position; }
	script_object* lua_game_object() const { lua.id = id; return &lua; }
	ALife::ERelationType tfGetRelationType(const CEntityAlive* o) const
	{
		static const ALife::ERelationType all[] = {ALife::eRelationTypeEnemy, ALife::eRelationTypeEnemy, ALife::eRelationTypeWorstEnemy,
			ALife::eRelationTypeNeutral, ALife::eRelationTypeFriend, ALife::eRelationTypeDummy};
		return all[(id * 3 + o->id + relation_bias + o->relation_bias) % 6];
	}
};
class CCustomMonster : public CEntityAlive {};
class CEnemyManager;
struct callback_stub
{
	CEnemyManager* owner; bool set;
	explicit operator bool() const { return set; }
	bool operator()(script_object* npc, script_object* enemy) const;
};
namespace script_workers
{
	static bool enemy_answer(const CCustomMonster*, const CEntityAlive*, bool&) { return false; }
	static void compare_enemy(const CCustomMonster*, const CEntityAlive*, bool) {}
}
struct cached_useful { u32 check_time = 0; u32 asked = 0; bool result = false; };
struct heard_enemy { bool known = false, store = false, given = false, between = false, note = false, note_id = false; cached_useful cache; };
#include "hearing_scripts.h"
class CEnemyManager
{
public:
	mutable u32 m_note_turn = 0;
	int zone_judged(const CEntityAlive* object, ALife::ERelationType relation, heard_enemy& answer) const;
	CCustomMonster* m_object;
	mutable xr_unordered_flat_map<xr_object_id, enemy_zones::claim> m_answer_zones;
	u32 m_answer_generation = 0;
	int m_answer_note = -1;
	mutable const CEntityAlive* m_asking = nullptr;
	mutable bool m_asking_claimed = false;
	callback_stub m_useful_callback; bool m_worker_route = false;
	int zone_answer(const CEntityAlive* object) const;
	int between_answer(const enemy_zones::claim& claim, const CEntityAlive* object, bool may_see) const;
	mutable int m_between_expected = enemy_zones::ask;
	bool answer_between(const CEntityAlive* enemy, double memory, double height, double range, double least, int weather);
	bool write_note(bool set, xr_object_id id) const;
	void answer_note(lua_State* state_with_table_on_top);
	bool answer_holds(const CEntityAlive* enemy, double true_upto, double false_beyond);
	void answers_reset();
	bool ask_script(const CEntityAlive* object) const;
};
#include "zones_part.h"

// ----------------------------------------------------------------------------------------------------------------------
enum { npcs = 24 };
struct npc { CCustomMonster object; CEnemyManager manager; lua_table storage; bool plain = true, plain_seen = true; int kind = 0, kind_seen = 0; };
struct world
{
	lua_State lua;
	npc all[npcs];
	int weather = 0, weather_seen = 0;
	u32 looked = u32(-1);
	bool zones; // this engine is told about zones
	bool between = true; // and about the rules between them
	int lie = 0; // 1: no number raised for an object, 2: a zone too wide, 3: a range between the zones too long
	size_t calls = 0;
	u32 sight = 0; // who sees whom changes with it, and nobody is told
	double night[4], rain[4]; // of the frame, per kind of the enemy
} *W;
static u32 mix(u32 a, u32 b, u32 c);
bool script_object::CheckObjectVisibility(script_object* other) { return mix(u32(id), u32(other->id), W->sight) % 3 != 0; }

// What the script looks at once per frame, and what it does when something changed
static void look()
{
	world& w = *W;
	if (w.looked == Device.dwFrame) return;
	w.looked = Device.dwFrame;
	// the hour and the rain of this frame; the engine is told them every frame, no number is raised for them
	for (int slot = 0; slot < 4; ++slot)
	{
		w.night[slot] = 1.0 - 0.05 * w.weather - 0.01 * slot;
		w.rain[slot] = 1.0 - 0.03 * ((Device.dwFrame / 7) % 4) - 0.02 * slot;
		if (w.zones) enemy_zones::weather[slot] = {w.night[slot], w.rain[slot], Device.dwFrame};
	}
	if (w.weather_seen != w.weather) { w.weather_seen = w.weather; enemy_zones::world().store(enemy_zones::next_serial()); }
	for (npc& n : w.all)
		if (n.plain_seen != n.plain || n.kind_seen != n.kind)
		{
			n.plain_seen = n.plain; n.kind_seen = n.kind;
			if (w.lie != 1) n.object.m_enemy_answers = enemy_zones::next_serial();
		}
}
static u32 mix(u32 a, u32 b, u32 c) { u32 h = a * 2654435761u ^ b * 40503u ^ c * 2246822519u; h ^= h >> 15; h *= 3266489917u; h ^= h >> 13; return h; }

// The enemy callback: xr_combat_ignore's enemy_callback with an is_enemy that has zones
bool callback_stub::operator()(script_object* self, script_object* enemy) const
{
	world& w = *W;
	++w.calls;
	look();
	npc& a = w.all[self->id - 65536u]; npc& b = w.all[enemy->id - 65536u];
	const float dist = b.object.position.distance_to(a.object.position);
	if (!a.object.alive || !b.object.alive) { a.storage.has = false; return false; } // is_enemy's first lines
	bool answer;
	bool claim = a.plain_seen && b.plain_seen;
	double near_ = 10.0 + a.kind_seen * 7 + b.kind_seen * 3 + w.weather_seen, far_ = b.kind_seen == 3 ? near_ : near_ + 25.5 + b.kind_seen;
	// Pairs whose answer follows the rules of the companions mod's is_enemy for two ordinary stalkers, at every distance
	const bool ruled = claim && (a.kind_seen + b.kind_seen) % 2 == 0;
	const int slot = b.kind_seen;
	const double memory = 20.0 + a.kind_seen * 9, height = b.kind_seen == 2 ? 12.0 : -1.0;
	const double range = a.kind_seen == 3 && b.kind_seen == 3 ? -1.0 : 30.0 + b.kind_seen * 6 + w.weather_seen;
	const double least = b.kind_seen == 1 ? -1.0 : 10.0 + a.kind_seen * 5;
	if (ruled)
	{
		// the zones as the add-on works them out (claim_zones)
		near_ = memory; far_ = HUGE_VAL;
		if (height >= 0 && height * 0.999 < near_) near_ = height * 0.999;
		if (range >= 0)
		{
			if (least >= 0) { if (least < near_) near_ = least; far_ = range > least ? range : least; }
			else { if (range < near_) near_ = range; far_ = range; }
		}
		// the function itself, line by line
		const double d = dist;
		answer = true;
		if (d > memory && !enemy->CheckObjectVisibility(self)) answer = false;
		else if (height >= 0 && d > height * 0.999 && std::fabs(double(a.object.position.y) - double(b.object.position.y)) > height
			&& !self->CheckObjectVisibility(enemy) && !enemy->CheckObjectVisibility(self)) answer = false;
		else if (range >= 0)
		{
			if (least < 0) { if (d > range) answer = false; }
			else if (d > least)
			{
				if (d > range) answer = false;
				else { volatile double left = range * w.night[slot]; left = left * w.rain[slot]; left = left * 1; if (d > left) answer = false; }
			}
		}
		CHECK(!(dist <= near_) || answer);
		CHECK(!(dist > far_) || !answer);
	}
	else if (!claim)
		answer = mix(u32(self->id), u32(enemy->id), u32(dist * 16)) % 2;
	else if (dist <= near_) answer = true;
	else if (dist > far_) answer = false;
	else answer = mix(u32(enemy->id), u32(self->id), u32(dist * 64)) % 3 != 0; // weather, sight: between the zones
	// db.storage[id].enemy_id
	if (answer) { if (a.object.tfGetRelationType(&b.object) >= ALife::eRelationTypeEnemy) { a.storage.has = true; a.storage.enemy_id = enemy->id; } }
	else a.storage.has = false;
	if (claim && w.zones)
		// the lie about a pair with rules reaches to where the weather makes them say no
		if (owner->answer_holds(&b.object, w.lie != 2 ? near_ : ruled ? std::fmin(near_ + 30, far_) : near_ + 3, far_) && ruled && w.between)
			owner->answer_between(&b.object, memory, height, w.lie == 3 && range >= 0 ? range + 6 : range, least, slot);
	return answer;
}

static world* make(bool zones, int lie)
{
	world* w = new world;
	w->zones = zones; w->lie = lie;
	for (int i = 0; i < npcs; ++i)
	{
		npc& n = w->all[i];
		n.object.id = xr_object_id(unsigned(i) + 65536u); n.object.m_enemy_answers = enemy_zones::next_serial(); n.object.position = {0, 0, 0};
		n.manager.m_object = &n.object; n.manager.m_useful_callback = {&n.manager, i % 9 != 8};
	}
	return w;
}

static size_t run(int lie, u32 seed, int frames, bool& equal)
{
	world* worlds[2] = {make(false, 0), make(true, lie)};
	std::mt19937 random(seed);
	size_t given = 0;
	equal = true;
	for (int w = 0; w < 2; ++w) // the scripts give their tables
	{
		W = worlds[w]; ai().engine.state = &W->lua;
		lua_State coroutine;
		for (npc& n : W->all)
			if (w && n.object.id % 7 != 6)
			{
				lua_State* from = n.object.id % 2 ? &coroutine : &W->lua;
				from->stack.push_back({1, &n.storage, 0});
				n.manager.answer_note(from);
				from->stack.pop_back();
			}
		CHECK(W->lua.stack.empty() && coroutine.stack.empty());
	}
	for (int frame = 0; frame < frames && equal; ++frame)
	{
		struct change { int what, who, value; float x, z; };
		std::vector<change> changes(random() % 6);
		for (change& c : changes) c = {int(random() % 14), int(random() % npcs), int(random() % 4), float(random() % 6000) / 100.f, float(random() % 1000) / 100.f};
		std::vector<std::pair<int, int>> questions(random() % 150);
		for (auto& q : questions) { q.first = int(random() % npcs); q.second = int(random() % npcs); if (random() % 3 == 0) q.second = (q.first + 1) % npcs; }
		const size_t change_at = questions.empty() ? 0 : random() % questions.size();
		bool answers[2][160]; double notes[2][160];
		for (int w = 0; w < 2; ++w)
		{
			W = worlds[w]; ai().engine.state = &W->lua;
			Device.dwFrame = u32(frame);
			const u32 before = enemy_zones::given;
			for (size_t i = 0; i < questions.size(); ++i)
			{
				if (i == change_at) // in the middle of a frame: counts from the next look
					for (const change& c : changes)
					{
						npc& n = W->all[c.who];
						switch (c.what)
						{
						case 0: n.plain = !n.plain; break;
						case 1: n.kind = c.value; break;
						case 2: if (c.value == 0) W->weather = (W->weather + 1) % 5; break;
						case 3: n.storage.meta = c.value == 0; break;
						case 4: n.storage.has = c.value % 2; n.storage.enemy_id = c.value; break; // another script writes the field
						case 5: n.object.relation_bias = c.value; break;
						case 7: if (c.value == 0) n.object.alive = !n.object.alive; break;
						case 8: W->sight += u32(c.value); break;
						case 6: if (c.value == 0) { n.manager.answers_reset(); if (w) { W->lua.stack.push_back({1, &n.storage, 0}); n.manager.answer_note(&W->lua); W->lua.stack.pop_back(); } } break;
						default: n.object.position = {c.x, c.what == 9 ? float(c.value) * 9.f : n.object.position.y, c.z}; break;
						}
					}
				npc& a = W->all[questions[i].first]; npc& b = W->all[questions[i].second];
				if (questions[i].first == questions[i].second) { answers[w][i] = false; notes[w][i] = 0; continue; }
				// What a listener would judge beforehand (mt_hearing 2) is what the question gets, and "ask" when the script is asked
				// (odd games; the engine knows one world, so the one without zones takes its look itself)
				const bool judges = w && seed % 2;
				if (judges) enemy_zones::before_judging(); else if (seed % 2) look();
				heard_enemy judged;
				const u32 asked = enemy_zones::asked, between_given = enemy_zones::count.between_given;
				const int beforehand = judges && a.manager.m_useful_callback ? a.manager.zone_judged(&b.object, a.object.tfGetRelationType(&b.object), judged) : int(enemy_zones::ask);
				answers[w][i] = a.manager.ask_script(&b.object);
				if (beforehand != enemy_zones::ask && !(judged.note && a.storage.meta))
					CHECK(asked == enemy_zones::asked && answers[w][i] == (beforehand == enemy_zones::yes) && judged.given &&
						(!judged.note || (a.storage.has == judged.note_id && (!judged.note_id || a.storage.enemy_id == b.object.id))));
				else if (judges && a.manager.m_useful_callback) // asked, or answered between the zones where somebody had to be seen
					CHECK(asked != enemy_zones::asked || between_given != enemy_zones::count.between_given);
				notes[w][i] = a.storage.has ? a.storage.enemy_id : -1;
				CHECK(W->lua.stack.empty());
			}
			if (w) given += enemy_zones::given - before;
		}
		for (size_t i = 0; i < questions.size(); ++i)
			if (answers[0][i] != answers[1][i] || notes[0][i] != notes[1][i]) equal = false;
		for (int i = 0; i < npcs; ++i)
			if (worlds[0]->all[i].storage.has != worlds[1]->all[i].storage.has ||
				(worlds[0]->all[i].storage.has && worlds[0]->all[i].storage.enemy_id != worlds[1]->all[i].storage.enemy_id)) equal = false;
	}
	CHECK(worlds[0]->lua.writes == 0);
	const size_t calls[2] = {worlds[0]->calls, worlds[1]->calls};
	for (int w = 0; w < 2; ++w)
	{
		W = worlds[w]; ai().engine.state = &W->lua;
		for (npc& n : W->all) n.manager.answers_reset();
		for (lua_table* t : W->lua.registry) CHECK(!t);
		delete worlds[w];
	}
	if (!lie && equal) CHECK(calls[1] + given == calls[0]);
	return equal ? given : 0;
}

int main(int argc, char**)
{
	// numbers are never given twice, also when several threads take them
	{
		std::vector<u32> got[4];
		std::vector<std::thread> threads;
		for (auto& g : got) threads.emplace_back([&g] { for (int i = 0; i < 20000; ++i) g.push_back(enemy_zones::next_serial()); });
		for (auto& t : threads) t.join();
		std::vector<bool> seen(1 << 20);
		for (auto& g : got) for (u32 v : g) { CHECK(v && v < seen.size() && !seen[v]); seen[v] = true; }
	}
	CHECK(enemy_zones::valid(5, 5) && !enemy_zones::valid(6, 5) && !enemy_zones::valid(NAN, 5) && !enemy_zones::valid(1, NAN) && enemy_zones::valid(-1, HUGE_VAL));
	const enemy_zones::claim c = {7, 8, 9, 10.0, 20.0};
	CHECK(enemy_zones::decide(c, 7, 8, 9, 10.f) == enemy_zones::yes && enemy_zones::decide(c, 7, 8, 9, 20.f) == enemy_zones::ask);
	CHECK(enemy_zones::decide(c, 7, 8, 9, std::nextafter(20.f, 30.f)) == enemy_zones::no && enemy_zones::decide(c, 7, 8, 9, NAN) == enemy_zones::ask);
	CHECK(enemy_zones::decide(c, 6, 8, 9, 1.f) == enemy_zones::ask && enemy_zones::decide(c, 7, 0, 9, 1.f) == enemy_zones::ask && enemy_zones::decide(c, 7, 8, 1, 1.f) == enemy_zones::ask);
	if (argc > 1) { printf("zones: numbers on threads ok\n"); return 0; }
	enemy_zones::report(0);
	luabind::functor<void> script_look{&look};
	enemy_zones::frame(&script_look);

	size_t given = 0, runs = 0;
	for (u32 seed = 1; seed <= 300; ++seed)
	{
		bool equal;
		given += run(0, seed, 60, equal);
		CHECK(equal);
		++runs;
	}
	CHECK(given > 100000);
	const enemy_zones::counts& n = enemy_zones::count;
	CHECK(n.between_claims > 10000 && n.between_given > 10000 && !n.between_compared && !n.between_different);
	const u32 between_on = n.between_given;
	// ai_enemy_between 0: the script answers between the zones as before
	enemy_zones::between_setting = 0;
	for (u32 seed = 1; seed <= 40; ++seed) { bool equal; run(0, seed, 60, equal); CHECK(equal); }
	CHECK(n.between_given == between_on && !n.between_compared);
	// 2: the script answers, the engine's answer is compared and never differs
	enemy_zones::between_setting = 2;
	for (u32 seed = 1; seed <= 40; ++seed) { bool equal; run(0, seed, 60, equal); CHECK(equal); }
	CHECK(n.between_given == between_on && n.between_compared > 1000 && !n.between_different);
	// a script that does not keep the deal is found out; with a wrong range between the zones the comparison finds it
	// while the answers stay the script's
	int caught[4] = {0, 0, 0, 0};
	for (u32 seed = 1; seed <= 40; ++seed) { bool equal; run(3, seed, 60, equal); CHECK(equal); }
	CHECK(n.between_different > 100);
	const u32 compared = n.between_compared, different = n.between_different;
	enemy_zones::between_setting = 1;
	for (int lie = 1; lie <= 3; ++lie)
		for (u32 seed = 1; seed <= 40; ++seed) { bool equal; run(lie, seed, 60, equal); caught[lie] += !equal; }
	CHECK(caught[1] > 20 && caught[2] > 20 && caught[3] > 20);
	CHECK(n.between_compared == compared && n.between_different == different);
	enemy_zones::scripts_closing();
	{
		// every question the callback got has exactly one reason
		const enemy_zones::counts& c = enemy_zones::count;
		CHECK(c.no_table + c.no_claim + c.old_world + c.old_self + c.old_other + c.between <= enemy_zones::asked);
		CHECK(c.no_table && c.no_claim && c.old_world && c.old_self && c.old_other && c.between && c.claims && c.cleared && c.looks);
		enemy_zones::report(100);
		CHECK(strstr(last_line, "in 100 frames"));
		puts(last_line);
	}
	printf("zones: %zu answers from zones in %zu games equal to the script's; lying scripts found in %d, %d and %d of 40\n", given, runs, caught[1], caught[2], caught[3]);
	printf("between the zones: %u answers by the engine; %u compared with the script's in test mode, %u different, all with the wrong range\n",
		between_on, compared, different);
}
