#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32;
#define IC inline
#define VERIFY(x)
#define DEBUG_INFO 0
template <typename T> struct xr_vector : std::vector<T> { using std::vector<T>::vector; };
struct Flags { u32 f; int is(u32 m) const { return (f & m) == m; } int test(u32 m) const { return (f & m) != 0; } };
struct SGameMtl { enum { flDynamic = 1, flSuppressShadows = 1 << 10, flSuppressWallmarks = 1 << 11 }; int id; Flags Flags; int GetID() { return id; } };
typedef std::vector<SGameMtl*>::iterator GameMtlIt;
struct { std::vector<SGameMtl*> m; u32 CountMaterial() { return m.size(); } u16 GetMaterialIdx(const char*) { return 0; }
	GameMtlIt FirstMaterial() { return m.begin(); } GameMtlIt LastMaterial() { return m.end(); } SGameMtl* GetMaterialByIdx(u16 i) { return m[i]; } } GMLib;
struct Fatal { u32 material; };
struct { void fatal(int, const char*, u32 material) { throw Fatal{material}; } } Debug;
namespace CDB { struct TRI { u32 verts[3]; union { u32 dummy; struct { u32 material : 14, suppress_shadows : 1, suppress_wm : 1, sector : 16; }; }; }; }
#include "block_ranges.h"
namespace now { struct CLevel { void Load_GameSpecific_CFORM(CDB::TRI*, u32); };
#include "now.h"
}
namespace before { struct CLevel { void Load_GameSpecific_CFORM(CDB::TRI*, u32); };
#include "before.h"
}
static u32 rnd() { static u32 s = 5; s = s * 1664525u + 1013904223u; return s >> 7; }

int main()
{
	int runs = 0, stops = 0;
	for (int list : {1, 5, 100, 126, 127, 128, 200, 400})
		for (int kind = 0; kind < 4; ++kind) // 1: IDs that occur twice, 2: IDs beyond 14 bits too, 3: a few triangles without a material
			for (u32 count : {0u, 2u, 1000u, 131072u, 131073u, 600000u})
			{
				GMLib.m.clear();
				std::vector<int> ids;
				for (int i = 0; i < list; ++i)
				{
					int id = kind == 1 ? rnd() % (list / 2 + 1) : kind == 2 && i % 5 == 0 ? 16384 + i : i * 37 % 16384;
					const bool moving = i && rnd() % 6 == 0;
					GMLib.m.push_back(new SGameMtl{id, {(rnd() & 0xc00u) | (moving ? 1u : 0u)}});
					if (!moving && id < 16384) ids.push_back(id);
				}
				if (ids.empty()) { GMLib.m[0]->id = 3; ids.push_back(3); }
				std::vector<CDB::TRI> a(count), b;
				for (auto& t : a) { for (u32& v : t.verts) v = rnd(); t.dummy = rnd() * 77; t.material = ids[rnd() % ids.size()]; }
				const u32 missing = kind == 3 && count ? 1 + rnd() % 3 : 0;
				u32 first = count;
				for (u32 i = 0; i < missing; ++i) { const u32 at = rnd() % count; a[at].material = 16383 - at % 50; first = std::min(first, at); }
				b = a;
				u32 stop_a = ~0u, stop_b = ~0u;
				try { now::CLevel().Load_GameSpecific_CFORM(a.data(), count); } catch (Fatal& f) { stop_a = f.material; }
				try { before::CLevel().Load_GameSpecific_CFORM(b.data(), count); } catch (Fatal& f) { stop_b = f.material; }
				// the old one stops at the first triangle without a material, so only what lies before it can be compared
				if (stop_a != stop_b || (stop_a != ~0u) != (missing != 0) || (first && memcmp(a.data(), b.data(), first * sizeof(a[0]))))
					return printf("differs: list %d kind %d count %u, %u %u\n", list, kind, count, stop_a, stop_b), 1;
				++runs; stops += missing != 0;
			}
	printf("same: %d runs, %d of them with a missing material\n", runs, stops);
}
