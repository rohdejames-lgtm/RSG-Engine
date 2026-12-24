// add, remove and object of CALifeObjectRegistry (cut out of the engine by run.sh) against a plain std::map: random
// adding and removing, ids up to the 20 bits of xr_object_id, the invalid id and ids that are none; a reader on another
// thread; and the time of the walk over all 65534 ids that scripts do.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <thread>
#include <vector>
typedef const char* LPCSTR; typedef unsigned u32;
#define IC inline
#define VERIFY(x) do { if (!(x)) { std::printf("VERIFY failed: %s\n", #x); std::exit(1); } } while (0)
#define THROW2(x, y) do {} while (0) // as in a release build
#define START_PROFILE(...) {
#define STOP_PROFILE }
#define xr_delete(p) do { delete p; p = nullptr; } while (0)
template <typename T> T* xr_new() { return new T(); }
#include "wide_id.h"
#ifndef OLD
#include "object_id_table.h"
#endif
namespace ALife { typedef xr_object_id _OBJECT_ID; }
struct CSE_ALifeDynamicObject { xr_object_id ID; u32 number; };
struct CALifeObjectRegistry
{
	typedef std::map<ALife::_OBJECT_ID, CSE_ALifeDynamicObject*> OBJECT_REGISTRY;
	OBJECT_REGISTRY m_objects;
#ifndef OLD
	object_id_table<CSE_ALifeDynamicObject> m_by_id;
#endif
	void add(CSE_ALifeDynamicObject* object);
	void remove(const ALife::_OBJECT_ID& id, bool no_assert = false);
	CSE_ALifeDynamicObject* object(const ALife::_OBJECT_ID& id, bool no_assert = false) const;
	void load(struct IReader& file_stream);
	CSE_ALifeDynamicObject* get_object(struct IReader& file_stream);
	const OBJECT_REGISTRY& objects() const { return m_objects; }
	OBJECT_REGISTRY& objects() { return m_objects; }
};
#include "registry_part.h"
struct IReader { std::vector<CSE_ALifeDynamicObject*> all; size_t next = 0; bool find_chunk(int) { return true; } u32 r_u32() { return u32(all.size()); } };
CSE_ALifeDynamicObject* CALifeObjectRegistry::get_object(IReader& r) { return r.all[r.next++]; }
#define OBJECT_CHUNK_DATA 0
#define R_ASSERT2(x, y) VERIFY(x)
template <typename... A> void Msg(const char*, A...) {}
#include "load_part.h"

int main(int argc, char**)
{
	std::mt19937 random(3);
	std::vector<CSE_ALifeDynamicObject> all;
	all.reserve(60000);
	{
		CALifeObjectRegistry registry; std::map<u32, CSE_ALifeDynamicObject*> plain;
		for (u32 n = 0; n < 60000; ++n)
		{
			const u32 id = (random() % 8) ? random() % 20000 : random() % (xr_wide_id_max + 1);
			if (random() % 3)
			{
				all.push_back({ xr_object_id(id), n });
				registry.add(&all.back()); plain.insert({ id, &all.back() }); // an id that is taken keeps its object
			}
			else { registry.remove(xr_object_id(id), true); plain.erase(id); }
			for (u32 ask : { id, u32(random() % 20000), u32(random() % (xr_wide_id_max + 1)), 65535u, 65534u, xr_wide_id_max })
			{
				const auto i = plain.find(ask);
				VERIFY(registry.object(xr_object_id(ask), true) == (i == plain.end() ? nullptr : i->second));
			}
		}
		VERIFY(!registry.object(xr_object_id(-1), true) && !registry.object(xr_object_id::from_number(1e9), true) && registry.m_objects.size() == plain.size());
	}
	{
		// another save: nothing of the one before may be found
		std::vector<CSE_ALifeDynamicObject> first, second; IReader one, two; CALifeObjectRegistry registry;
		for (u32 i = 0; i < 3000; ++i) { first.push_back({ xr_object_id(i * 2), i }); second.push_back({ xr_object_id(i * 3), i }); }
		for (auto& o : first) one.all.push_back(&o);
		for (auto& o : second) two.all.push_back(&o);
		registry.load(one); registry.load(two);
		for (u32 i = 0; i < 10000; ++i) VERIFY(registry.object(xr_object_id(i), true) == (i % 3 || i >= 9000 ? nullptr : &second[i / 3]));
	}
	{
		// objects come and go while another thread asks for some that stay (sound and hearing threads do)
		CALifeObjectRegistry registry; std::vector<CSE_ALifeDynamicObject> stay, go;
		for (u32 i = 0; i < 1000; ++i) { stay.push_back({ xr_object_id(i * 5), i }); go.push_back({ xr_object_id(6000u + i * 200u), i }); }
		for (auto& o : stay) registry.add(&o);
#ifndef OLD // the tree turns its nodes while it is asked
		std::thread reader([&] { for (u32 n = 0; n < 200000; ++n) { const u32 i = n % 1000; VERIFY(registry.object(stay[i].ID, true) == &stay[i]);
			CSE_ALifeDynamicObject* const o = registry.object(go[i].ID, true); VERIFY(!o || o == &go[i]); } });
#endif
		for (u32 round = 0; round < 20; ++round) { for (auto& o : go) registry.add(&o); for (auto& o : go) registry.remove(o.ID); }
#ifndef OLD
		reader.join();
#endif
	}
	if (argc > 1)
	{
		CALifeObjectRegistry registry; std::vector<CSE_ALifeDynamicObject*> made;
		for (u32 i = 0; i < 25000; ++i) made.push_back(new CSE_ALifeDynamicObject{ xr_object_id(1u + (i * 48271u) % 65000u), i });
		for (auto* o : made) registry.add(o);
		double best = 1e9; u32 found = 0;
		for (int r = 0; r < 15; ++r)
		{
			std::vector<char> cold(48 << 20, char(r)); found += u32(cold[r * 4096] & 0); // in the game the tree is not in the cache
			const auto a = std::chrono::steady_clock::now();
			for (u32 i = 1; i < 65535; ++i) found += registry.object(xr_object_id(i), true) != nullptr;
			best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count());
		}
		std::printf("walk over 65534 ids, %zu objects: %.2f ms (%u found)\n", registry.m_objects.size(), best, found / 15);
		for (auto* o : made) delete o;
	}
	std::printf("object_registry: passed\n");
}
