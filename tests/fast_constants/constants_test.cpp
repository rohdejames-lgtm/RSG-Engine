#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>
#include "matrix_columns.h"
#define CHECK(x) do { if (!(x)) { std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)
#define VERIFY(...)
#define PGO(...)
#define USE_DX11
#define IC inline
#define ICF inline
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32;
template <class T> T _min(T a, T b) { return a < b ? a : b; }

struct Matrix
{
	typedef Matrix Self; typedef Matrix& SelfRef;
	float m[4][4];
#include "matrix.inc"
};

enum { CB_BufferIndexMask = 0xF, CB_BufferTypeMask = 0x70, CB_BufferPixelShader = 0x10, CB_BufferVertexShader = 0x20, CB_BufferGeometryShader = 0x30,
	CB_BufferHullShader = 0x40, CB_BufferDomainShader = 0x50, CB_BufferComputeShader = 0x60 };
struct ID3DBuffer { int id; };
struct dx10ConstantBuffer { ID3DBuffer b; int refs = 0; ID3DBuffer* GetBuffer() { return &b; } };
struct ref_cbuffer
{
	dx10ConstantBuffer* p = nullptr;
	ref_cbuffer() = default; ref_cbuffer(dx10ConstantBuffer* q) : p(q) { if (p) ++p->refs; } ref_cbuffer(const ref_cbuffer& o) : ref_cbuffer(o.p) {}
	~ref_cbuffer() { if (p) --p->refs; }
	ref_cbuffer& operator=(const ref_cbuffer& o) { if (o.p) ++o.p->refs; if (p) --p->refs; p = o.p; return *this; }
	dx10ConstantBuffer* _get() const { return p; } dx10ConstantBuffer* operator->() const { return p; } operator bool() const { return p; }
	bool operator==(const ref_cbuffer& o) const { return p == o.p; } bool operator!=(const ref_cbuffer& o) const { return p != o.p; }
};
struct CBackend; struct R_constant; struct Handler { void setup(CBackend&, R_constant*); }; struct R_constant { Handler* handler; int id; };
struct R_constant_table
{
	typedef std::vector<std::pair<u32, ref_cbuffer>> cb_table; cb_table m_CBTable[1];
	std::vector<R_constant*> bound; bool bound_known = true;
};
// The driver: what is bound, and every call
struct ID3DDeviceContext
{
	int slot[7][14] = {}; std::vector<int> calls;
	void set(int type, u32 at, u32 n, ID3DBuffer** b) { calls.insert(calls.end(), {type, int(at), int(n)}); for (u32 i = 0; i < n; ++i) calls.push_back(slot[type][at + i] = b[i] ? b[i]->id : 0); }
	void PSSetConstantBuffers(u32 a, u32 n, ID3DBuffer** b) { set(1, a, n, b); } void VSSetConstantBuffers(u32 a, u32 n, ID3DBuffer** b) { set(2, a, n, b); }
	void GSSetConstantBuffers(u32 a, u32 n, ID3DBuffer** b) { set(3, a, n, b); } void HSSetConstantBuffers(u32 a, u32 n, ID3DBuffer** b) { set(4, a, n, b); }
	void DSSetConstantBuffers(u32 a, u32 n, ID3DBuffer** b) { set(5, a, n, b); } void CSSetConstantBuffers(u32 a, u32 n, ID3DBuffer** b) { set(6, a, n, b); }
};
struct { ID3DDeviceContext* c; ID3DDeviceContext* get_context(u32) { return c; } } HW;
struct Part { void unmap() {} void UnmapConstants() {} };
struct CBackend
{
	enum { MaxCBuffers = 14 };
	Part xforms, hemi, bus_object, tree, LOD, StateManager; R_constant_table* ctable = nullptr; u32 context_id = 0; void forget_constants() {}
	ref_cbuffer m_aVertexConstants[14], m_aPixelConstants[14], m_aGeometryConstants[14], m_aHullConstants[14], m_aDomainConstants[14], m_aComputeConstants[14];
	u16 m_cbuffers_used[7] = {};
	bool CBuffersNeedUpdate(ref_cbuffer*, ref_cbuffer*, u32&, u32&); void bind_constant_buffers(R_constant_table*); void set_Constants(R_constant_table*);
};
void Handler::setup(CBackend&, R_constant*) {}
int ps_r2_fast_constants = 0;
#include "backend.inc"
}

int main()
{
	std::mt19937 g(1); auto whole = [&](int a, int b) { return std::uniform_int_distribution<int>(a, b)(g); };
	for (int n = 0; n < 300000; ++n)
	{
		Matrix a, b, x, y; for (int i = 0; i < 16; ++i) a.m[0][i] = std::normal_distribution<float>(0, n % 3 ? 1 : 500)(g), b.m[0][i] = std::normal_distribution<float>(0, 2)(g);
		if (n % 5 == 0) for (int i = 0; i < 4; ++i) a.m[i][3] = b.m[i][3] = i == 3;
		x.mul(a, b); matrix_columns::mul(y.m[0], a.m[0], b.m[0]); CHECK(!std::memcmp(&x, &y, 64));
		x.mul_43(a, b); matrix_columns::mul_43(y.m[0], a.m[0], b.m[0]); CHECK(!std::memcmp(&x, &y, 64));
	}
	std::vector<dx10ConstantBuffer> buffers(40); for (int i = 0; i < 40; ++i) buffers[i].b.id = i + 1;
	std::vector<R_constant_table> tables(60);
	for (auto& t : tables) for (int n = whole(1, 9); n; --n) t.m_CBTable[0].push_back({u32(whole(1, 6) << 4 | (whole(0, 5) ? whole(0, 4) : whole(0, 13))), ref_cbuffer(&buffers[whole(0, 39)])});
	int held[40]; for (int i = 0; i < 40; ++i) held[i] = buffers[i].refs;
	size_t calls = 0;
	{
		CBackend slow, fast, mixed; ID3DDeviceContext a, b, c;
		for (int n = 0; n < 100000; ++n)
		{
			R_constant_table* t = &tables[whole(0, 59)];
			ps_r2_fast_constants = 0; HW.c = &a; slow.set_Constants(t);
			ps_r2_fast_constants = 1; HW.c = &b; fast.set_Constants(t);
			ps_r2_fast_constants = whole(0, 1); HW.c = &c; mixed.set_Constants(t); // the switch flipped at any moment
			CHECK(a.calls == b.calls && a.calls == c.calls); calls += a.calls.size(); a.calls.clear(); b.calls.clear(); c.calls.clear();
			CHECK(!std::memcmp(slow.m_cbuffers_used, fast.m_cbuffers_used, sizeof(slow.m_cbuffers_used)) && !std::memcmp(slow.m_cbuffers_used, mixed.m_cbuffers_used, sizeof(slow.m_cbuffers_used)));
			ref_cbuffer* all[] = {nullptr, fast.m_aPixelConstants, fast.m_aVertexConstants, fast.m_aGeometryConstants, fast.m_aHullConstants, fast.m_aDomainConstants, fast.m_aComputeConstants};
			for (int type = 1; type < 7; ++type) for (int s = 0; s < 14; ++s) CHECK((fast.m_cbuffers_used[type] >> s & 1) == bool(all[type][s]));
		}
	}
	for (int i = 0; i < 40; ++i) CHECK(buffers[i].refs == held[i]);
	std::printf("matrices the same to the bit; 100000 table changes: the same %zu numbers to the driver, references even\n", calls);
}
