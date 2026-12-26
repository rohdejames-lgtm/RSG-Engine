// The room test against a made-up card whose usage is reported late
#include "../../src/Layers/xrRenderDX10/video_room.h"
#include <cstdio>

static int failures = 0;
#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); failures++; } } while (0)
typedef unsigned long long u64_t;
const u64_t MB = 1ull << 20, GB = 1ull << 30;

int main()
{
	// Share per card, with about 90 % of it as the budget Windows gives
	const double cards[] = {4, 6, 8, 10, 12, 16, 24};
	for (double card : cards)
		printf("card %2.0f GB: textures wait in RAM once %.2f GB are used\n", card, video_room::limit(u64_t(card * 0.9 * GB)) / double(GB));
	CHECK(video_room::limit(0) == 0);
	CHECK(video_room::limit(4 * GB) == 0);
	for (u64_t budget = 0; budget < 48 * GB; budget += 100 * MB)
	{
		const u64_t limit = video_room::limit(budget);
		CHECK(limit == 0 || budget - limit >= 4 * GB); // always 4 GB free
		CHECK(limit <= budget * 6 / 10 + 1);
	}

	// 3000 textures of 1.4 MB in 5 seconds, and Windows counts them up to 400 ms late
	for (double card : cards)
	{
		video_room room;
		const u64_t budget = u64_t(card * 0.9 * GB), before = 1200 * MB, size = 1400 * 1024;
		u64_t made = 0, history[3000] = {};
		int asked = 0;
		for (int i = 0; i < 3000; i++)
		{
			const unsigned now = 4294967000u + i * 5000 / 3000; // the clock goes round meanwhile
			const int late = i >= 240 ? i - 240 : 0;
			if (room.take(size, now, [&](u64_t& usage, u64_t& b) { asked++; usage = before + history[late]; b = budget; return true; }))
				made += size;
			history[i] = made;
		}
		CHECK(asked <= 11);
		CHECK(made == 0 || before + made <= video_room::limit(budget));
		if (card <= 6) CHECK(made < 300 * MB);
		if (card >= 16) CHECK(made == 3000 * size);
	}

	// Nobody knows the budget: in RAM as before, asked again later
	{
		video_room room;
		int asked = 0;
		const auto unknown = [&](u64_t&, u64_t&) { asked++; return false; };
		for (unsigned now = 0; now < 2000; now += 10) CHECK(!room.take(MB, now, unknown));
		CHECK(asked == 4);
		CHECK(room.take(MB, 3000, [](u64_t& usage, u64_t& b) { usage = GB; b = 11 * GB; return true; }));
	}
	printf(failures ? "%d FAILED\n" : "video_room: ok\n", failures);
	return failures != 0;
}
