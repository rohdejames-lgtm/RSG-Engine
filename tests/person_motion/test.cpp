// person_motion.h with a made-up animation file
#include <cstdio>
#include <cstdarg>
#include <map>
#include <string>
#include <vector>
typedef unsigned int u32; typedef char string256[256];
template <size_t N> int xr_sprintf(char (&d)[N], const char* f, ...) { va_list a; va_start(a, f); int r = vsnprintf(d, N, f, a); va_end(a); return r; }
#include "person_motion.h"
struct File { std::map<std::string, int> cycle, fx; int ID_Cycle_Safe(const char* n) { auto i = cycle.find(n); return i == cycle.end() ? 0 : i->second; } int ID_FX_Safe(const char* n) { auto i = fx.find(n); return i == fx.end() ? 0 : i->second; } };
int bad = 0; void check(bool ok, const char* t) { printf("%s %s\n", ok ? "ok  " : "FAIL", t); bad += !ok; }
int main()
{
	using namespace person_motion; std::vector<int> legs, torso; File f;
	f.cycle = {{"norm_walk_fwd_0", 1}, {"norm_walk_fwd_1", 2}, {"norm_torso_0_walk_0", 3}, {"norm_torso_0_walk_1", 4}};
	load_second(&f, "norm_walk_fwd_", legs); load_second(&f, "norm_torso_0_walk_", torso); bool same = legs.empty() && torso.empty();
	for (u32 id = 0; id < 70000; ++id) same &= select(2, legs, number(id, 0)) == 2 && select(4, torso, number(id, 0)) == 4;
	check(same, "no versions: everybody keeps the usual motion");
	f.cycle["norm_walk_fwd_0_p1"] = 99; load_second(&f, "norm_walk_fwd_", legs); check(legs.empty(), "versions of another motion are not taken");
	for (int i = 1; i <= 3; ++i) { f.cycle["norm_walk_fwd_1_p" + std::to_string(i)] = 100 + i; f.cycle["norm_torso_0_walk_1_p" + std::to_string(i)] = 200 + i; }
	f.cycle["norm_walk_fwd_1_p5"] = 105; load_second(&f, "norm_walk_fwd_", legs); load_second(&f, "norm_torso_0_walk_", torso);
	check(legs.size() == 3 && torso.size() == 3, "three versions, the one after a gap is left out");
	bool pair = true; int n[4] = {}; for (u32 id = 0; id < 65535; ++id) { u32 k = number(id, (u32)legs.size()); int l = select(2, legs, k), t = select(4, torso, k); pair &= l - 100 == t - 200 && l > 100; ++n[l - 100]; }
	check(pair, "legs and upper body: the same number for every ID"); check(n[1] == 21845 && n[2] == 21845 && n[3] == 21845, "all versions used equally");
	torso.pop_back(); check(select(4, torso, 3) == 4 && select(4, torso, 2) == 202, "upper body without that number: the usual one, never another number");
	File g; g.cycle = {{"a_1", 1}, {"a_3_p1", 7}}; g.fx = {{"a_3", 2}}; load_second(&g, "a_", legs); check(legs.size() == 1 && legs[0] == 7, "index 1 is the second motion that exists");
	return bad != 0;
}
