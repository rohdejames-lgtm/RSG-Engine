// See run.sh
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include "net_export_rule.h"

#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

int main()
{
	typedef net_export_rule::facts facts;
	const uint32_t longest = net_export_rule::longest;
	static const char text[] = "dialog";
	{
		net_export_rule r;
		facts f;
		f.stamp = 100; f.health = 1.f; f.team_squad_group = 0x010203; f.game_vertex = 7;
		CHECK(r.due(1000, 0, f, false)); // the first one at once
		CHECK(!r.due(1001, 0, f, false) && !r.due(1016, 0, f, false));
		// every fact alone makes a copy, once
		facts g = f; g.stamp = 101;
		CHECK(r.due(1020, 0, g, false) && !r.due(1021, 0, g, false));
		g.health = 0.99f;
		CHECK(r.due(1022, 0, g, false) && !r.due(1023, 0, g, false));
		g.team_squad_group = 0x010204;
		CHECK(r.due(1024, 0, g, false) && !r.due(1025, 0, g, false));
		g.game_vertex = 8;
		CHECK(r.due(1026, 0, g, false) && !r.due(1027, 0, g, false));
		g.dialog = text;
		CHECK(r.due(1028, 0, g, false) && !r.due(1029, 0, g, false));
		// a save, a level change, going offline: always, and it counts as the last copy
		CHECK(r.due(1030, 0, g, true) && r.due(1030, 0, g, true) && !r.due(1031, 0, g, false));
		// nothing changes: after the longest time all the same, not before
		CHECK(!r.due(1030 + longest - 1, 0, g, false) && r.due(1030 + longest, 0, g, false));
		CHECK(!r.due(1031 + longest, 0, g, false));
		// dead: health 0 stays 0, no copies but the slow ones; a health that is no number: every time
		g.health = 0.f;
		CHECK(r.due(3000, 0, g, false) && !r.due(3001, 0, g, false));
		g.health = std::nanf("");
		CHECK(r.due(3002, 0, g, false) && r.due(3003, 0, g, false));
		// forgotten (a new life of the object): at once
		g.health = 1.f;
		CHECK(r.due(3004, 0, g, false) && !r.due(3005, 0, g, false));
		r.forget();
		CHECK(r.due(3006, 0, g, false));
	}
	// those who came online in one frame do not write together later: the second copy is spread by the id
	{
		const int count = 200;
		net_export_rule rules[count];
		facts f;
		int most = 0, sum = 0;
		for (uint32_t now = 5000; now < 5000 + 4 * longest; now += 10)
		{
			int copies = 0;
			for (int i = 0; i < count; ++i)
				copies += rules[i].due(now, uint32_t(i * 37), f, false);
			if (now == 5000)
				CHECK(copies == count);
			else
			{
				if (copies > most) most = copies;
				sum += copies;
			}
		}
		CHECK(most <= count / 20); // 10 of 500 ms: a fiftieth each, with room for the ids that fall together
		CHECK(sum >= count * 3 && sum <= count * 4 + count); // each about once in the longest time
	}
	// the clock near its wrap: an early time minus the id part is far in the past, which is "long ago"
	{
		net_export_rule r;
		facts f;
		CHECK(r.due(3, 499, f, false)); // remembered time is before 0
		CHECK(r.due(4, 499, f, false)); // and that reads as longer than the longest time: one more copy, no harm
		CHECK(!r.due(5, 499, f, false));
		net_export_rule late;
		CHECK(late.due(0xfffffff0u, 0, f, false) && !late.due(0xfffffffau, 0, f, false));
		CHECK(!late.due(0x00000010u, 0, f, false) && late.due(0xfffffff0u + longest, 0, f, false));
	}
	printf("net_export_rule: ok\n");
	return 0;
}
