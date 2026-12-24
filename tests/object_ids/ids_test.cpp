#include <new>
#include <cstdio>
// The id type, its stored form and the id generator. The stored form is tested with the engine's own
// functions: run.sh cuts them out of NET_utils.cpp and FS.cpp (streams.inc).
#include "engine.h"
#include "src/xrGame/id_generator.h"
#include "id_generator_stock.h"
#include <chrono>
#include <deque>
#include <random>
#include <set>

typedef CWideIDGenerator<u32, xr_wide_id_escape, xr_wide_id_max> generator;
// As xrServer.h had it, but for the one id 65534: the new one does not hand it out (it is the escape)
typedef CID_Generator<u32, u8, u16, u8, u16, 0, u16(-3), 256, u16(-1)> stock_generator;

static const u32 values[] = {0, 1, 255, 256, 65532, 65533, 65534, 65535, 65536, 65537, 131070, 131071, 0xA5A5A, 1048574, 1048575};

static bool dies(void (*what)())
{
	try { what(); }
	catch (const fatal&) { return true; }
	return false;
}

static void type_test()
{
	CHECK(xr_object_id(-1) == 0xFFFF && xr_object_id(u32(-1)) == 0xFFFF && !xr_object_id(u32(-1)).valid());
	CHECK(xr_object_id(65536u) != 0xFFFF && xr_object_id(65536u).valid() && xr_object_id(65536u).value() == 65536);
	CHECK(xr_object_id::from_number(-1.) == 0xFFFF && xr_object_id::from_number(65535.) == 0xFFFF);
	CHECK(xr_object_id::from_number(70000.) == 70000 && xr_object_id::from_number(70000.7) == 70000);
	CHECK(xr_object_id::from_number(1048575.) == 1048575 && !xr_object_id::from_number(1048576.).valid());
	CHECK(!xr_object_id::from_number(4294967295.).valid() && !xr_object_id::from_number(0. / zero).valid());
	for (int v = -65535; v < 0; v += 7) // what the stock binding made of a negative number
		CHECK(xr_object_id::from_number(v) == u32(u16(v)));
	CHECK(xr_spawn_id(65534u).next() == 65536 && xr_spawn_id(65533u).next() == 65534 && xr_spawn_id(7u).next() == 8);
	CHECK(!xr_spawn_id(xr_wide_id_max).next().valid() && !xr_spawn_id::invalid().next().valid());
}

template <typename W, typename R>
static void stream_test(W& w, R& (*reader)(W&), u32 (*size)(W&))
{
	for (u32 v : values)
	{
		const u32 before = size(w);
		w.w_id(xr_object_id(v));
		CHECK(size(w) - before == (v == 65534 || v > 65535 ? 6u : 2u));
		w.w_u16(0x1234);
	}
	R& r = reader(w);
	for (u32 v : values)
	{
		xr_object_id id;
		r.r_id(id);
		CHECK(id.value() == v);
		CHECK(r.r_u16() == 0x1234);
	}
}

static NET_Packet& packet_reader(NET_Packet& p) { p.r_pos = 0; return p; }
static u32 packet_size(NET_Packet& p) { return p.B.count; }
static IReader& memory_reader(IWriter& w) { static IReader r(nullptr, 0); r = IReader(w.data.data(), int(w.data.size())); return r; }
static u32 memory_size(IWriter& w) { return u32(w.data.size()); }

static void old_form_test()
{
	// Every id below 65534 and the invalid one: the two bytes of the stock engine, and back
	const u32 written = g_wide_ids_written;
	for (u32 v = 0; v < 65536; ++v)
	{
		if (v == 65534)
			continue;
		NET_Packet p;
		p.w_id(xr_graph_id(v));
		CHECK(p.B.count == 2 && p.B.data[0] == u8(v) && p.B.data[1] == u8(v >> 8));
		CHECK(p.r_wide_id() == v && p.r_pos == 2);
	}
	CHECK(g_wide_ids_written == written);

	// 65534 of an old file, with anything behind it that is not the mark
	const u32 behind[] = {0, 1, 0xFFFFFFFF, 0xA5A00000 /* id 0 needs no escape */, 0xA5A0FFFF, 0xA5B10000, 0x3F800000};
	for (u32 next : behind)
	{
		NET_Packet p;
		p.w_u16(65534);
		p.w_u32(next);
		CHECK(p.r_wide_id() == 65534 && p.r_pos == 2);
		IWriter w;
		w.w_u16(65534);
		w.w_u32(next);
		IReader r(w.data.data(), 6);
		CHECK(r.r_wide_id() == 65534 && r.r_u32() == next);
	}
	// and at the end of the data
	for (int extra = 0; extra < 4; ++extra)
	{
		NET_Packet p;
		p.w_u16(65534);
		for (int i = 0; i < extra; ++i)
			p.w_u8(0xA5);
		CHECK(p.r_wide_id() == 65534 && p.r_pos == 2);
		IWriter w;
		w.w_u16(65534);
		for (int i = 0; i < extra; ++i)
			w.w_u8(0xA5);
		IReader r(w.data.data(), int(w.data.size()));
		CHECK(r.r_wide_id() == 65534 && r.elapsed() == extra);
	}
	CHECK(g_wide_ids_written == written);
	NET_Packet p;
	p.w_id(xr_object_id(65536u));
	CHECK(g_wide_ids_written == written + 1); // the save is marked
	CHECK(dies([] { NET_Packet q; q.w_wide_id(xr_wide_id_max + 1); }));
}

static void generator_test()
{
	static generator g;
	static stock_generator s;
	std::mt19937 random(1);

	// As long as the reserve is not touched: the same ids as the stock generator, whatever is freed and asked for
	std::vector<u32> used;
	std::set<u32> in_use;
	u32 time = 1;
	const auto same = [&]
	{
		const u32 id = g.tfGetID();
		CHECK(id == s.tfGetID(u16(-1)));
		used.push_back(id);
		in_use.insert(id);
	};
	for (int i = 0; i < 40000; ++i)
		same();
	for (int i = 0; i < 300000; ++i)
	{
		if (used.size() > 64000 || (random() % 2 && used.size() > 30000))
		{
			const size_t at = random() % used.size();
			g.vfFreeID(used[at], time);
			s.vfFreeID(u16(used[at]), time);
			in_use.erase(used[at]);
			used[at] = used.back();
			used.pop_back();
			time += random() % 3;
		}
		else if (random() % 8 == 0)
		{
			const u32 id = random() % 65000;
			if (in_use.count(id))
				continue;
			CHECK(g.tfGetID(id) == id && s.tfGetID(u16(id)) == id);
			used.push_back(id);
			in_use.insert(id);
		}
		else
			same();
	}

	// All of them: each once, never 65535, the low ones first
	g.reset();
	const u32 total = g.free_count();
	CHECK(total == xr_wide_id_max + 1 - 2);
	std::vector<bool> seen(xr_wide_id_max + 1);
	u32 first_high = 0;
	for (u32 i = 0; i < total; ++i)
	{
		const u32 id = g.tfGetID();
		CHECK(id <= xr_wide_id_max && id != 65535 && id != 65534 && !seen[id]);
		seen[id] = true;
		if (id > 65535 && !first_high)
			first_high = i;
	}
	CHECK(first_high == 65534 - 1024);
	CHECK(g.free_count() == 0);
	CHECK(dies([] { g.tfGetID(); }));

	// Low ones that are free again go first once there are enough of them
	for (u32 id = 0; id < 4000; ++id)
		g.vfFreeID(id * 7, 5);
	for (u32 i = 0; i < 4000 - 1024; ++i)
		CHECK(g.tfGetID() < 65534);
	// Invalid, unknown and twice freed ids do no harm
	const u32 before = g.free_count();
	g.vfFreeID(65535, 9);
	g.vfFreeID(xr_wide_id_max + 1, 9);
	g.vfFreeID(u32(-1), 9);
	g.vfFreeID(100000, 9);
	g.vfFreeID(100000, 9);
	CHECK(g.free_count() == before + 1);

	// Ids of a save, high ones and 65534 among them, are taken as asked for and only once
	g.reset();
	for (u32 id : {0u, 65533u, 65534u, 65536u, 700000u, 1048575u})
		CHECK(g.tfGetID(id) == id);
	CHECK(dies([] { g.tfGetID(700000); }) && dies([] { g.tfGetID(65534); }) && dies([] { g.tfGetID(xr_wide_id_max + 1); }));
	g.vfFreeID(65534, 1);
	CHECK(g.tfGetID(65534) == 65534);
	std::set<u32> all = {0, 65533, 65534, 65536, 700000, 1048575};
	for (u32 i = 0; i < total - 5; ++i)
		CHECK(all.insert(g.tfGetID()).second);

	// A long game with more than 65535 objects alive: no id twice, none used again right after it was freed
	g.reset();
	std::set<u32> alive;
	std::deque<u32> order;
	for (int i = 0; i < 90000; ++i)
	{
		order.push_back(g.tfGetID());
		CHECK(alive.insert(order.back()).second);
	}
	u32 highest = 0;
	for (int i = 0; i < 500000; ++i)
	{
		const u32 gone = order.front();
		order.pop_front();
		alive.erase(gone);
		g.vfFreeID(gone, 10 + i);
		const u32 id = g.tfGetID();
		CHECK(id != gone && alive.insert(id).second);
		order.push_back(id);
		highest = std::max(highest, id);
	}
	printf("90000 alive, 500000 turnovers: highest id %u\n", highest);

	g.reset();
	g.high_ids_only();
	CHECK(g.tfGetID(0) == 0 && g.tfGetID() == 65536 && g.tfGetID() == 65537 && g.tfGetID(5) == 5);

	// Information only
	static generator h;
	using clock = std::chrono::steady_clock;
	const auto ns = [](clock::time_point a, clock::time_point b, int n) { return double(std::chrono::duration_cast<std::chrono::nanoseconds>(b - a).count()) / n; };
	s.~stock_generator();
	new (&s) stock_generator();
	for (int i = 0; i < 30000; ++i)
		h.tfGetID(), s.tfGetID(u16(-1));
	const auto t0 = clock::now();
	for (int i = 0; i < 100000; ++i)
		h.vfFreeID(h.tfGetID(), i);
	const auto t1 = clock::now();
	for (int i = 0; i < 100000; ++i)
		s.vfFreeID(s.tfGetID(u16(-1)), i);
	const auto t2 = clock::now();
	printf("one id taken and freed: %.0f ns, stock %.0f ns; generator %zu bytes, stock %zu\n", ns(t0, t1, 100000), ns(t1, t2, 100000), sizeof(g), sizeof(s));
}

int main()
{
	{
		// An id nobody gave a value is a small one, whatever was in the memory before
		alignas(xr_object_id) unsigned char memory[sizeof(xr_object_id)];
		for (unsigned char& byte : memory) byte = 0xCD;
		const xr_object_id* id = new (memory) xr_object_id;
		if (id->value() != 0) { std::puts("an id without a value is garbage"); return 1; }
	}
	type_test();
	{
		NET_Packet p;
		stream_test<NET_Packet, NET_Packet>(p, packet_reader, packet_size);
		IWriter w;
		stream_test<IWriter, IReader>(w, memory_reader, memory_size);
	}
	old_form_test();
	generator_test();
	puts("ids_test: ok");
}
