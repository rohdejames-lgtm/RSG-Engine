// The vertices of a long path search never move: the search keeps pointers to them (src/xrGame/vertex_allocator_fixed.h).
// Uses the real allocator header and the real xalloc / xr_vector (cut out of _stl_extensions.h by run.ps1 into containers.inc).
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <type_traits>
#include <iterator>
typedef unsigned int u32;
#define IC inline
#define VERIFY(x)
#define VERIFY2(x, y)
static int live = 0;
template <class T> T* xr_alloc(u32 n) { ++live; return (T*)malloc(size_t(n) * sizeof(T)); }
template <class T> void xr_free(T*& p) { if (p) { --live; free((void*)p); p = 0; } }
template <class T, class... A> T* xr_new(A&&... a) { return new (xr_alloc<T>(1)) T(std::forward<A>(a)...); }
template <class T> void xr_delete(T*& p) { if (p) { p->~T(); xr_free(p); } }
inline void* xr_malloc(u32 n) { ++live; return malloc(n); }
#include "containers.inc"
#include "vertex_allocator_fixed.h"
struct Vertex { typedef u32 _index_type; float g, h, f; Vertex* back; u32 index; char rest[28]; };
int main()
{
	int moved = 0, wrong = 0, at_end;
	const u32 R = 65536, N = R * 40;
	{
		CVertexAllocatorFixed<R>::CDataStorage<Vertex> a;
		for (int search = 0; search < 3; ++search)
		{
			a.init();
			std::vector<Vertex*> p(N);
			for (u32 i = 0; i < N; ++i) { p[i] = &a.create_vertex(); p[i]->index = i + search; }
			if (a.get_visited_node_count() != N) ++wrong;
			// every pointer still has its own number, and a second pass gives the same places
			for (u32 b = 0; b < N / R; ++b) for (u32 i = b * R + 1; i < (b + 1) * R; ++i) if (p[i] != p[i - 1] + 1) ++wrong;
			a.init();
			for (u32 i = 0; i < R * 9; ++i) if (&a.create_vertex() != p[i]) ++moved;
		}
		a.init();
	}
	at_end = live;
	printf("moved %d, wrong %d, blocks not freed %d\n", moved, wrong, at_end);
	const bool ok = !moved && !wrong && !at_end;
	puts(ok ? "PASS" : "FAIL"); return ok ? 0 : 1;
}
