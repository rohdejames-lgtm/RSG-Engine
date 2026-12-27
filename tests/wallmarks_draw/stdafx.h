// The few engine types WallmarksEngine.cpp uses, for a build with g++
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>
#define R_R4 4
#define RENDER 4
#define IC inline
#define ICF inline
#define TRUE 1
#define FALSE 0
#define VERIFY(x)
#define VERIFY2(x, t)
#define PROF_EVENT(...)
#define PROF_THREAD(...)
#define PROF_CAT(...)
#define EPS_L 0.001f
#define CopyMemory memcpy
#define CULL_NONE 1
#define CULL_CCW 3
#define D3DPT_TRIANGLELIST 4
typedef uint32_t u32; typedef uint16_t u16; typedef uint8_t u8; typedef int BOOL; typedef unsigned long DWORD;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); abort(); } } while (0)
inline void Msg(const char*, ...) {}
template <class T> using xr_vector = std::vector<T>;
template <class K, class V> using xr_unordered_map = std::unordered_map<K, V>;
template <class T, class... A> T* xr_new(A&&... a) { return new T(std::forward<A>(a)...); }
template <class T> void xr_delete(T*& p) { delete p; p = nullptr; }
#define ZeroMemory(p, n) memset(p, 0, n)
template <class T> T _max(T a, T b) { return a < b ? b : a; }
template <class T> T _min(T a, T b) { return a < b ? a : b; }
template <class T> void clamp(T& v, T a, T b) { v = v < a ? a : v > b ? b : v; }
inline float _abs(float x) { return std::fabs(x); }
inline int iFloor(float x) { return int(std::floor(x)); }
inline float deg2rad(float x) { return x * .0174533f; }
inline u32 color_rgba(u32 r, u32 g, u32 b, u32 a) { return a << 24 | r << 16 | g << 8 | b; }
inline DWORD GetCurrentThreadId() { return DWORD(std::hash<std::thread::id>()(std::this_thread::get_id())); }

struct Fvector2 { float x, y; void set(const Fvector2& o) { *this = o; } };
struct Fvector
{
	float x, y, z;
	Fvector& set(float a, float b, float c) { x = a; y = b; z = c; return *this; }
	Fvector& set(const Fvector& v) { return *this = v; }
	Fvector& sub(const Fvector& a, const Fvector& b) { return set(a.x - b.x, a.y - b.y, a.z - b.z); }
	Fvector& mad(const Fvector& a, const Fvector& d, float m) { return set(a.x + d.x * m, a.y + d.y * m, a.z + d.z * m); }
	Fvector& crossproduct(const Fvector& a, const Fvector& b) { return set(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
	float dotproduct(const Fvector& v) const { return x * v.x + y * v.y + z * v.z; }
	float distance_to_sqr(const Fvector& v) const { Fvector d; d.sub(*this, v); return d.dotproduct(d); }
	bool similar(const Fvector& v, float e) const { return _abs(x - v.x) < e && _abs(y - v.y) < e && _abs(z - v.z) < e; }
	Fvector& mknormal(const Fvector& a, const Fvector& b, const Fvector& c) { Fvector p, q; p.sub(b, a); q.sub(c, a); crossproduct(p, q); float m = 1 / std::sqrt(dotproduct(*this)); return set(x * m, y * m, z * m); }
};
struct Fsphere { Fvector P; float R; };
struct Fbox
{
	Fvector a, b;
	void set(const Fvector& p, const Fvector& q) { a = p; b = q; }
	void grow(float s) { a.x -= s; a.y -= s; a.z -= s; b.x += s; b.y += s; b.z += s; }
	void get_CD(Fvector& c, Fvector& d) { c.set((a.x + b.x) / 2, (a.y + b.y) / 2, (a.z + b.z) / 2); d.sub(b, c); }
	void invalidate() { a.set(1e9f, 1e9f, 1e9f); b.set(-1e9f, -1e9f, -1e9f); }
	void modify(const Fvector& p) { a.set(std::min(a.x, p.x), std::min(a.y, p.y), std::min(a.z, p.z)); b.set(std::max(b.x, p.x), std::max(b.y, p.y), std::max(b.z, p.z)); }
	void getsphere(Fvector& P, float& R) { Fvector d; get_CD(P, d); R = std::sqrt(d.dotproduct(d)); }
};
// Marks lie in the xz plane here, so the texture matrix only needs a scale and an offset
struct Fmatrix
{
	Fvector at{}; float s = 1, _43 = 0;
	void build_camera(const Fvector& p, const Fvector&, const Fvector&) { at = p; }
	void build_camera_dir(const Fvector& p, const Fvector&, const Fvector&) { at = p; }
	void scale(float a, float, float) { s = a; }
	void rotateZ(float) {}
	void mulA_43(const Fmatrix& m) { s *= m.s; }
	void transform_tiny(Fvector& d, const Fvector& v) const { d.set((v.x - at.x) * s, (v.z - at.z) * s, 0); }
};
inline Fmatrix Fidentity;
typedef xr_vector<Fvector> sPoly;
enum { FRUSTUM_P_LRTB };
struct CFrustum
{
	void CreateFromMatrix(const Fmatrix&, int) {}
	sPoly* ClipPoly(sPoly& s, sPoly& d) { d = s; return &d; }
	bool testSphere_dirty(const Fvector& p, float) const { return p.x > -40; }
};
namespace FVF
{
	enum { F_LIT };
	struct LIT { Fvector p; u32 color; Fvector2 t; void set(const Fvector& q, u32 c, float u, float v) { p = q; color = c; t = {u, v}; } };
}

struct xrCriticalSection { std::recursive_mutex m; void Enter() { m.lock(); } void Leave() { m.unlock(); } };
struct xrCriticalSectionGuard { xrCriticalSection& c; xrCriticalSectionGuard(xrCriticalSection& s) : c(s) { c.Enter(); } ~xrCriticalSectionGuard() { c.Leave(); } };
inline bool g_late_tasks = false; // the task runs in wait() only: no worker was free
struct xr_task_group
{
	std::vector<std::thread> t; std::vector<std::function<void()>> f; std::mutex m; // a task may run() others
	template <class F> void run(const F& fn) { std::lock_guard<std::mutex> g(m); if (g_late_tasks) f.push_back(fn); else t.emplace_back(fn); }
	void wait()
	{
		for (;;)
		{
			std::thread one; std::function<void()> late;
			{
				std::lock_guard<std::mutex> g(m);
				if (!t.empty()) { one = std::move(t.back()); t.pop_back(); }
				else if (!f.empty()) { late = std::move(f.back()); f.pop_back(); }
				else return;
			}
			if (one.joinable()) one.join(); else late();
		}
	}
};

struct Shader { std::atomic<int> refs{0}; int id; };
struct ref_shader
{
	Shader* p = nullptr;
	ref_shader() {} ref_shader(Shader* s) : p(s) { if (p) ++p->refs; } ref_shader(const ref_shader& o) : ref_shader(o.p) {}
	~ref_shader() { if (p) --p->refs; }
	ref_shader& operator=(const ref_shader& o) { if (o.p) ++o.p->refs; if (p) --p->refs; p = o.p; return *this; }
	bool operator==(const ref_shader& o) const { return p == o.p; }
};
struct Geom { u32 vb_stride = sizeof(FVF::LIT); };
struct Buffer { std::vector<char> mem; bool mapped = false; };
typedef Buffer ID3DVertexBuffer; typedef Buffer ID3DIndexBuffer;
struct D3D_BUFFER_DESC { u32 ByteWidth, Usage, BindFlags, CPUAccessFlags; }; struct D3D11_MAPPED_SUBRESOURCE { void* pData; };
enum { D3D_USAGE_DYNAMIC, D3D_BIND_VERTEX_BUFFER, D3D_BIND_INDEX_BUFFER, D3D_CPU_ACCESS_WRITE, D3D_MAP_WRITE_DISCARD };
#define FAILED(x) ((x) < 0)
#define SUCCEEDED(x) ((x) >= 0)
#define _RELEASE(p) do { delete p; p = nullptr; } while (0)
inline int g_buffers = 0;
struct CHW
{
	enum { IMM_CTX_ID };
	struct Dev { int CreateBuffer(D3D_BUFFER_DESC* d, int, Buffer** b) { *b = new Buffer; (*b)->mem.resize(d->ByteWidth); return 0; } } dev, *pDevice = &dev;
	struct Ctx
	{
		int Map(Buffer* b, int, int, int, D3D11_MAPPED_SUBRESOURCE* m) { CHECK(!b->mapped); b->mapped = true; memset(b->mem.data(), 0xcd, b->mem.size()); m->pData = b->mem.data(); return 0; }
		void Unmap(Buffer* b, int) { CHECK(b->mapped); b->mapped = false; }
	} ctx; Ctx* get_context(int) { return &ctx; }
	struct { void increment_stats_vb(Buffer*) { ++g_buffers; } void decrement_stats_vb(Buffer*) { --g_buffers; } void increment_stats_ib(Buffer*) { ++g_buffers; } void decrement_stats_ib(Buffer*) { --g_buffers; } } stats_manager;
};
inline CHW HW;
struct ref_geom { Geom g; Buffer *vb = nullptr, *ib = nullptr; void create(int, int, void*) {} void create(int, Buffer* v, Buffer* i) { vb = v; ib = i; } void destroy() {} Geom* operator->() { return &g; } };

template <class T> struct intrusive_ptr
{
	struct { T* t; int use_count() const { return t->refs; } } p;
	intrusive_ptr(T* t = nullptr) { p.t = t; if (t) ++t->refs; } intrusive_ptr(const intrusive_ptr& o) : intrusive_ptr(o.p.t) {}
	~intrusive_ptr() { if (p.t && !--p.t->refs) delete p.t; }
	intrusive_ptr& operator=(intrusive_ptr o) { std::swap(p.t, o.p.t); return *this; }
	T* get() const { return p.t; } T* operator->() const { return p.t; } T& operator*() const { return *p.t; } explicit operator bool() const { return !!p.t; } bool operator!() const { return !p.t; }
};
struct IRender_Sector { int id; }; struct CSector : IRender_Sector {};
#include "WallmarkIndex.h"
class CSkeletonWallmark;
class CKinematics
{
public:
	void AddWallmark(const Fmatrix*, const Fvector&, const Fvector&, ref_shader&, float, float) {}
	float at = 0; // where the body is now
	void ForgetWallmark(const CSkeletonWallmark&) {} // tested in tests/wallmarks
	void PlaceWallmark(CSkeletonWallmark& wm) const;
	void RenderWallmark(const intrusive_ptr<CSkeletonWallmark>& wm, FVF::LIT*& V, u32 first, u32 faces);
	void RenderWallmarkCorners(const intrusive_ptr<CSkeletonWallmark>& wm, FVF::LIT*& V, const u16* corners, u32 count);
	bool seen = true; bool SeenLately() const { return seen; }
};
class CSkeletonWallmark
{
public:
	struct WMFace { Fvector vert[3]; Fvector2 uv[3]; u16 bone_id[3][4]; float weight[3][3]; };
	std::atomic<int> refs{0}; xr_vector<WMFace> m_Faces; WallmarkIndex m_Index;
	CKinematics* parent; ref_shader shader; u32 faces; int throw_at; Fsphere m_Bounds; float start, end; float x = m_Bounds.P.x; std::atomic<bool> m_Replaced{false};
	CSkeletonWallmark(CKinematics* p, const ref_shader& s, u32 f, int t, const Fsphere& b, float ts, float te) : parent(p), shader(s), faces(f), throw_at(t), m_Bounds(b), start(ts), end(te)
	{
		// a strip: neighbours share corners, except where texture or bones differ
		m_Faces.resize(faces);
		for (u32 i = 0; i < faces; ++i) for (u32 k = 0; k < 3; ++k)
		{
			WMFace& F = m_Faces[i]; const u32 v = i + k;
			F.vert[k].set(float(v), float(v % 7), 0); F.uv[k].x = v % 50 == 9 ? float(i) : float(v); F.uv[k].y = 1;
			for (u16& b : F.bone_id[k]) b = u16(v % 40 == 3 ? i : v); for (float& w : F.weight[k]) w = float(v % 5);
		}
	}
	CKinematics* Parent() const { return parent; } ref_shader Shader() { return shader; } u32 VCount() { return faces * 3; }
	float TimeStart() { return start; } float TimeEnd() { return end; }
};
inline void CKinematics::PlaceWallmark(CSkeletonWallmark& wm) const { wm.m_Bounds.P.x = wm.x + at; }
inline void wm_corner(CSkeletonWallmark& wm, u32 f, u32 k, FVF::LIT& V)
{
	const auto& F = wm.m_Faces[f];
	V.set(Fvector().set(F.vert[k].x + F.bone_id[k][0], F.vert[k].y + F.weight[k][1], wm.m_Bounds.P.x), 5, F.uv[k].x, F.uv[k].y);
}
inline void CKinematics::RenderWallmark(const intrusive_ptr<CSkeletonWallmark>& wm, FVF::LIT*& V, u32 first, u32 faces)
{
	for (u32 f = first; f < first + faces; ++f)
		for (u32 k = 0; k < 3; ++k, ++V)
		{
			if (int(f) == wm->throw_at) throw 1;
			wm_corner(*wm, f, k, *V);
		}
}
inline void CKinematics::RenderWallmarkCorners(const intrusive_ptr<CSkeletonWallmark>& wm, FVF::LIT*& V, const u16* corners, u32 count)
{
	for (u32 i = 0; i < count; ++i, ++V)
	{
		if (wm->throw_at >= 0) throw 1;
		wm_corner(*wm, corners[i] / 3, corners[i] % 3, *V);
	}
}

namespace CDB
{
	enum { OPT_FULL_TEST };
	struct TRI { u32 verts[3]; u32 dummy; }; struct RESULT { int id; }; struct MODEL { std::vector<TRI> tris; std::vector<Fvector> verts; };
	struct Collector
	{
		std::vector<TRI> t; std::vector<Fvector> v;
		void clear() { t.clear(); v.clear(); } void reserve(u32) {}
		TRI* getT() { return t.data(); } Fvector* getV() { return v.data(); }
		void add_face_packed_D(const Fvector& a, const Fvector& b, const Fvector& c, u32) { u32 n = u32(v.size()); v.push_back(a); v.push_back(b); v.push_back(c); t.push_back({{n, n + 1, n + 2}, 0}); }
		// a tree in place of real neighbours: every triangle found gets into the mark
		void calc_adjacency(xr_vector<u32>& a) { a.assign(t.size() * 3, u32(-1)); for (u32 i = 1; i < t.size(); ++i) a[(i - 1) / 2 * 3 + (i - 1) % 2] = i; }
	};
}
struct xrXRC
{
	std::vector<CDB::RESULT> r;
	void box_options(int) {}
	void box_query(CDB::MODEL* m, const Fvector& c, const Fvector& d)
	{
		r.clear();
		for (u32 i = 0; i < m->tris.size(); ++i) { const Fvector& p = m->verts[m->tris[i].verts[0]]; if (_abs(p.x - c.x) <= d.x && _abs(p.z - c.z) <= d.z) r.push_back({int(i)}); }
	}
	u32 r_count() { return u32(r.size()); } CDB::RESULT* r_begin() { return r.data(); }
};
struct Level { struct { CDB::MODEL model; CDB::MODEL* GetStaticModel() { return &model; } CDB::TRI* GetStaticTris() { return model.tris.data(); } } ObjectSpace; };
inline Level level; inline Level* g_pGameLevel = &level;

// The vertex stream and the backend write down every draw
struct Draw { int shader, cull; std::string bytes; bool operator==(const Draw& o) const { return shader == o.shader && cull == o.cull && bytes == o.bytes; } };
inline std::vector<Draw> draws; inline std::thread::id render_thread;
struct Stream
{
	std::vector<FVF::LIT> mem; bool locked = false; u32 used = 0;
	int Buffer() { return 0; }
	void* Lock(u32 n, u32, u32& off) { CHECK(!locked && std::this_thread::get_id() == render_thread && n <= 1024 * 16 * 3); locked = true; off = 0; mem.assign(n, FVF::LIT()); return mem.data(); }
	void Unlock(u32 n, u32) { CHECK(locked && n <= mem.size()); locked = false; used = n; }
};
struct dxRenderDeviceRender { Stream Vertex; static dxRenderDeviceRender& Instance() { static dxRenderDeviceRender d; return d; } };
struct CBackend
{
	int shader = 0, cull = CULL_CCW;
	void set_xform_world(const Fmatrix&) {} void set_xform_view(const Fmatrix&) {} void set_xform_project(const Fmatrix&) {}
	void set_Shader(const ref_shader& s) { shader = s.p->id; } ref_geom* geom = nullptr; void set_Geometry(ref_geom& g) { geom = &g; } void set_CullMode(int c) { cull = c; }
	void Render(int, u32 base, u32, u32 verts, u32 first, u32 tris)
	{
		CHECK(geom->ib && !geom->ib->mapped && !geom->vb->mapped && (base + verts) * sizeof(FVF::LIT) <= geom->vb->mem.size());
		const FVF::LIT* v = (FVF::LIT*)geom->vb->mem.data() + base; const u16* n = (u16*)geom->ib->mem.data() + first; std::string bytes;
		for (u32 i = 0; i < tris * 3; ++i) { CHECK(n[i] < verts); bytes.append((const char*)(v + n[i]), sizeof(FVF::LIT)); }
		draws.push_back({shader, cull, bytes}); read_bytes += verts * sizeof(FVF::LIT) + tris * 6;
	}
	size_t read_bytes = 0;
	void Render(int, u32 off, u32 tris)
	{
		if (geom->vb) { CHECK(!geom->vb->mapped); draws.push_back({shader, cull, std::string(geom->vb->mem.data() + off * sizeof(FVF::LIT), tris * 3 * sizeof(FVF::LIT))}); read_bytes += tris * 3 * sizeof(FVF::LIT); return; }
		auto& v = dxRenderDeviceRender::Instance().Vertex; CHECK(tris * 3 == v.used); draws.push_back({shader, cull, std::string((char*)(v.mem.data() + off), tris * 3 * sizeof(FVF::LIT))});
	}
};
inline CBackend RCache;
struct Timer { void Begin() {} void End() {} };
struct Stats { Timer RenderDUMP_WM; u32 RenderDUMP_WMS_Count, RenderDUMP_WMD_Count, RenderDUMP_WMT_Count; };
inline Stats statistic;
// with a name: an unnamed type gives every file its own Device with some compilers, and its own clock
struct DeviceOfTest { float fTimeGlobal = 0; u32 dwFrame = 0; Fvector vCameraPosition{}, vCameraDirection{0, 0, 1}, vCameraTop{0, 1, 0}; Fmatrix mProject, mView; Stats* Statistic = &statistic; }; inline DeviceOfTest Device;
#define RDEVICE Device
struct Impl
{
	struct { bool is_sector_visible(CSector* s) { return s->id != 2; } void r_dsgraph_render_wmarks() {} } GMBase;
	CFrustum ViewBase; CSector sectors[4]{};
	CBackend& get_imm_command_list() { return RCache; }
	IRender_Sector* detectLastSector(const Fvector& p) { int i = int(_abs(p.x)) % 4; return &sectors[i]; }
};
inline Impl RImplementation;
struct Rand { float randF(float a, float b) { return (a + b) / 2; } }; inline Rand Random;
extern float ps_r__WallmarkTTL, ps_r__WallmarkSHIFT, ps_r__WallmarkSHIFT_V;
