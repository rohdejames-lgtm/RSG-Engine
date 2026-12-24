#include "../../src/xrCore/crash_frames.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#define CHECK(e) do { if (!(e)) { printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #e); exit(1); } } while (0)

int main()
{
	const unsigned max = crash_frames::first_max + crash_frames::last_max;
	for (unsigned depth : {0u, 1u, 63u, 64u, 65u, 127u, 128u, 129u, 191u, 192u, 193u, 1000u, 200000u})
	{
		static crash_frames f;
		f.count = 0;
		for (unsigned i = 0; i < depth; ++i)
			f.add(0x140000000ull + i);
		CHECK(f.kept() == (depth < max ? depth : max) && f.kept() + f.skipped() == depth);
		for (unsigned i = 0; i < f.kept(); ++i)
		{
			unsigned number;
			const unsigned long long address = f.get(i, number);
			CHECK(address == 0x140000000ull + number); // the frame is the one its number says
			CHECK(number == (i < crash_frames::first_max ? i : depth - f.kept() + i)); // the innermost and the outermost ones
		}
	}

	static crash_text t;
	t.clear();
	t.add("a ").number(0).add(" ").number(1234567890123ull).add(" ").number(7, 10, 2).add(" ").hex(0).add(" ").hex(0x140566C1Aull).add(nullptr);
	CHECK(std::string(t.data, t.size) == "a 0 1234567890123 07 0x0 0x140566c1a");
	t.clear();
	t.hex(~0ull);
	CHECK(std::string(t.data, t.size) == "0xffffffffffffffff");
	for (int i = 0; i < 1000; ++i)
		t.add("0123456789").hex(~0ull);
	CHECK(t.size == crash_text::size_max);
	printf("crash_frames_test: ok\n");
}
