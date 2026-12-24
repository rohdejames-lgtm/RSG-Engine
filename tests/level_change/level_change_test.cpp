// change_level() cut out of the engine, against just enough of a game: after a failed autosave nothing may be left changed,
// the player stays and can try again; after a good one everything is as it always was.
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>
typedef unsigned u32; typedef unsigned short u16; typedef const char* LPCSTR; typedef char string256[256];
static const float flt_max = 3e38f;
#define VERIFY(x) do { if (!(x)) { std::printf("VERIFY %s\n", #x); ++bad; } } while (0)
#define CHECK(x) do { if (!(x)) { std::printf("wrong: %s, line %d\n", #x, __LINE__); ++bad; } } while (0)
static int bad = 0;
struct Fvector { float x, y, z; Fvector& set(float a, float b, float c) { x = a; y = b; z = c; return *this; } bool operator==(const Fvector& o) const { return x == o.x && y == o.y && z == o.z; } };
struct SRotation { float yaw, pitch, roll; bool operator==(const SRotation& o) const { return yaw == o.yaw && pitch == o.pitch && roll == o.roll; } };
struct shared_str { std::string s; shared_str(const char* c = "") : s(c) {} const char* operator*() const { return s.c_str(); } const char* c_str() const { return s.c_str(); } };
namespace GameGraph { typedef u16 _GRAPH_ID; typedef u32 _LEVEL_ID; }
struct place { u16 m_tGraphID; u32 m_tNodeID; Fvector o_Position, o_Angle; bool operator==(const place& o) const { return m_tGraphID == o.m_tGraphID && m_tNodeID == o.m_tNodeID && o_Position == o.o_Position && o_Angle == o.o_Angle; } };
struct CSE_ALifeObject : place { u16 m_holderID = 0xffff; SRotation o_torso; };
struct NET_Packet { place to; void r_id(u16& v) { v = to.m_tGraphID; } void r(u32* v, size_t) { *v = to.m_tNodeID; } bool second = false; void r_vec3(Fvector& v) { v = second ? to.o_Angle : to.o_Position; second = true; } };
static CSE_ALifeObject actor, car;
static bool scripts_told = false, client_saved = false;
struct { void ClientSend() {} void ClientSave() { client_saved = true; } } level_; auto& Level() { return level_; }
struct { const char* UserName = "Tester"; } Core;
static std::string logo, text, text_name; static std::vector<std::string> logged;
struct application { void LoadScreenSetLevelLogo(const char* n) { logo = n; } } the_app, *pApp = &the_app;
struct level_info { shared_str n; const shared_str& name() const { return n; } };
struct graph_ { bool valid_vertex_id(u16 v) { return v < 100; } struct vx { u16 v; u32 level_id() { return v / 10; } }; vx held; vx* vertex(u16 v) { held = { v }; return &held; }
	struct hd { level_info l; level_info& level(u32 n) { l.n = shared_str(("level" + std::to_string(n)).c_str()); return l; } } h; hd& header() { return h; } } game_graph_;
struct { graph_& game_graph() { return game_graph_; } } ai_; auto& ai() { return ai_; }
static char* strconcat(int, char* d, const char* a, const char* b) { std::string s = std::string(a) + b; return std::strcpy(d, s.c_str()); }
static char* strconcat(int, char* d, const char* a, const char* b, const char* c) { std::string s = std::string(a) + b + c; return std::strcpy(d, s.c_str()); }
static void Msg(const char* f, ...) { logged.push_back(f); }

struct CALifeUpdateManager
{
	bool m_changing_level = false; shared_str line{ "Tester - quicksave/single/alife/load" }; shared_str* m_server_command_line = &line;
	bool fail = false; place saved_actor, saved_car; std::string saved_name; int saves = 0;
	struct { CSE_ALifeObject* actor() { return &::actor; } } g; auto& graph() { return g; }
	struct { CSE_ALifeObject* object(u16) { return &car; } } o; auto& objects() { return o; }
	void save(const char* name) { ++saves; saved_name = name; saved_actor = actor; saved_car = car; }
	bool last_save_failed() { return fail; }
	void show_save_text(const char* t, const char* n) { text = t; text_name = n; }
	bool change_level(NET_Packet& net_packet);
};
#include "change_level_part.h"

int main()
{
	const place here{ 11, 1234, { 1, 2, 3 }, { 0, .5f, 0 } }, there{ 42, 77, { 9, 8, 7 }, { .1f, .2f, .3f } }, parked{ 12, 1235, { 1, 2, 4 }, { 0, 1, 0 } };
	const SRotation torso{ .4f, .3f, .2f };
	for (int driving = 0; driving < 2; ++driving)
	{
		CALifeUpdateManager m;
		auto unchanged = [&] { return (place&)actor == here && (place&)car == parked && actor.o_torso == torso; };
		(place&)actor = here; (place&)car = parked; actor.o_torso = torso; actor.m_holderID = driving ? 7 : 0xffff;
		const std::string line = *m.line; logo.clear(); text.clear(); logged.clear();
		NET_Packet p; p.to = there; m.fail = true;
		CHECK(!m.change_level(p) && m.saves == 1);        // not told to the client: it stays on this level
		CHECK(unchanged());                              // where the player and the car stand
		CHECK(line == *m.line);                          // "restart" loads what it would have loaded before
		CHECK(!m.m_changing_level && logo.empty() && !text.empty() && text_name == "Tester - autosave" && logged.size() == 1);

		text.clear(); logged.clear(); m.fail = false; p = NET_Packet(); p.to = there; // the player makes room and tries again
		CHECK(m.change_level(p) && m.saves == 2 && m.m_changing_level && unchanged());
		CHECK(m.saved_name == "Tester - autosave" && m.saved_actor == there && (!driving || m.saved_car == there));
		CHECK(!std::strcmp(*m.line, "Tester - autosave/single/alife/load") && text.empty() && logged.empty());
#ifndef OLD
		CHECK(logo == "level4");
#endif
		p = NET_Packet(); p.to = there; CHECK(!m.change_level(p) && m.saves == 2); // only once
	}
	std::printf(bad ? "level_change: %d wrong\n" : "level_change: all as it should be\n", bad);
	return bad != 0;
}
