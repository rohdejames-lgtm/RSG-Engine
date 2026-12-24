// dx10StateManager.cpp, now and before, with the same random calls: at every draw the same rasterizer state is bound
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>
typedef uint32_t u32; typedef unsigned UINT; typedef uint8_t UINT8; typedef int BOOL; typedef float FLOAT; typedef int INT;
#define TRUE 1
#define FALSE 0
#define VERIFY(x)
#define CHECK(x) do { if (!(x)) { std::printf("FAILED %s:%d %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)
#define USE_DX11
struct D3D_RASTERIZER_DESC { int FillMode, CullMode; BOOL FrontCounterClockwise; INT DepthBias; FLOAT DepthBiasClamp, SlopeScaledDepthBias; BOOL DepthClipEnable, ScissorEnable, MultisampleEnable, AntialiasedLineEnable; };
struct Face { int StencilFailOp, StencilDepthFailOp, StencilPassOp, StencilFunc; };
struct D3D_DEPTH_STENCIL_DESC { BOOL DepthEnable; int DepthWriteMask, DepthFunc; BOOL StencilEnable; UINT8 StencilReadMask, StencilWriteMask; Face FrontFace, BackFace; };
struct D3D_BLEND_DESC { struct { int BlendEnable; UINT8 RenderTargetWriteMask; } RenderTarget[8]; };
template <class D> struct State { D d; void GetDesc(D* to) { *to = d; } };
typedef State<D3D_RASTERIZER_DESC> ID3DRasterizerState; typedef State<D3D_DEPTH_STENCIL_DESC> ID3DDepthStencilState; typedef State<D3D_BLEND_DESC> ID3DBlendState;
typedef int D3D_CULL_MODE, D3D_FILL_MODE, D3D_COMPARISON_FUNC, D3D_STENCIL_OP, D3DCULL, D3DFILLMODE, D3DCMPFUNC, D3DSTENCILOP;
enum { D3D_DEPTH_WRITE_MASK_ZERO, D3D_DEPTH_WRITE_MASK_ALL };
namespace dx10StateUtils
{
	inline int ConvertCullMode(int m) { return m; } inline int ConvertFillMode(int m) { return m; } inline int ConvertCmpFunction(int m) { return m; } inline int ConvertStencilOp(int m) { return m; }
	template <class D> void ResetDescription(D& d) { std::memset(&d, 0, sizeof(d)); }
	inline void ResetDescription(D3D_RASTERIZER_DESC& d) { std::memset(&d, 0, sizeof(d)); d.FillMode = d.CullMode = 3; d.DepthClipEnable = d.MultisampleEnable = TRUE; }
}
template <class D> struct Cache { std::vector<State<D>*> all; int asked = 0; State<D>* GetState(D& d) { ++asked; for (auto* s : all) if (!std::memcmp(&s->d, &d, sizeof(d))) return s; all.push_back(new State<D>{d}); return all.back(); } };
static Cache<D3D_RASTERIZER_DESC> RSManager; static Cache<D3D_DEPTH_STENCIL_DESC> DSSManager; static Cache<D3D_BLEND_DESC> BSManager;
struct Context { ID3DRasterizerState* r = nullptr; void RSSetState(ID3DRasterizerState* s) { r = s; } void OMSetDepthStencilState(ID3DDepthStencilState*, UINT) {} void OMSetBlendState(ID3DBlendState*, const FLOAT*, UINT) {} };
static struct { Context c[2]; Context* get_context(u32 id) { return &c[id]; } } HW;
struct R_constant {}; struct CBackend { u32 context_id; void set_c(R_constant*, float) {} };
static int ps_r3_depth_clip = 1;
namespace now {
#include "state_h.inc"
#include "state.inc"
}
namespace before {
#include "state_old_h.inc"
#include "state_old.inc"
}
template <class M> static std::vector<D3D_RASTERIZER_DESC> play(u32 seed, int context, int& asked)
{
	std::mt19937 g(seed); CBackend b{u32(context)}; std::vector<D3D_RASTERIZER_DESC> drawn; RSManager.asked = 0; M m(b); ps_r3_depth_clip = 1;
	std::vector<ID3DRasterizerState*> passes{nullptr}; for (int i = 0; i < 6; ++i) { D3D_RASTERIZER_DESC d; dx10StateUtils::ResetDescription(d); d.CullMode = 1 + i % 3; d.DepthBias = i / 3; passes.push_back(RSManager.GetState(d)); }
	RSManager.asked = 0;
	for (int i = 0; i < 20000; ++i) switch (g() % 32)
	{
		case 0: m.SetMultisample(g() % 2); break; case 1: m.EnableScissoring(g() % 2); break; case 2: m.OverrideScissoring(g() % 2, g() % 2); break; case 3: m.SetFillMode(2 + g() % 2); break;
		case 4: if (g() % 20 == 0) ps_r3_depth_clip = g() % 2; break; case 5: if (g() % 20 == 0) { m.Reset(); HW.c[context].r = nullptr; } break;
		case 6: case 7: case 8: case 9: m.SetRasterizerState(passes[g() % passes.size()]); break;
		case 10: case 11: case 12: case 13: case 14: case 15: case 16: case 17: case 18: m.SetCullMode(1 + g() % 3); break;
		default: { m.Apply(); D3D_RASTERIZER_DESC d; std::memset(&d, 0, sizeof(d)); if (HW.c[context].r) d = HW.c[context].r->d; drawn.push_back(d); }
	}
	asked += RSManager.asked; return drawn;
}
// What particles do: the state of their pass, the cull mode of the effect, a draw, and the cull mode back
template <class M> static std::vector<D3D_RASTERIZER_DESC> particles(int& asked)
{
	CBackend b{0}; M m(b); std::vector<D3D_RASTERIZER_DESC> drawn; std::vector<ID3DRasterizerState*> passes; ps_r3_depth_clip = 1;
	for (int i = 0; i < 2; ++i) { D3D_RASTERIZER_DESC d; dx10StateUtils::ResetDescription(d); d.DepthBias = i; passes.push_back(RSManager.GetState(d)); }
	RSManager.asked = 0;
	for (int frame = 0; frame < 20; ++frame) { m.Reset(); for (int i = 0; i < 100; ++i) { if (i % 3 == 0) m.SetRasterizerState(passes[i / 3 % 2]); m.SetCullMode(i % 10 ? 1 : 2); m.Apply(); drawn.push_back(HW.c[0].r->d); m.SetCullMode(3); } }
	asked = RSManager.asked; return drawn;
}
int main()
{
	int asked = 0, asked_before = 0; size_t draws = 0;
	for (u32 seed = 1; seed < 40; ++seed) { const auto a = play<before::dx10StateManager>(seed, 0, asked_before), b = play<now::dx10StateManager>(seed, 1, asked); CHECK(a.size() == b.size() && !std::memcmp(a.data(), b.data(), a.size() * sizeof(a[0]))); draws += a.size(); }
	CHECK(asked <= asked_before);
	const auto a = particles<before::dx10StateManager>(asked_before), b = particles<now::dx10StateManager>(asked); CHECK(a.size() == b.size() && !std::memcmp(a.data(), b.data(), a.size() * sizeof(a[0])));
	CHECK(asked <= 20 * 4 && asked_before >= 2000); std::printf("rasterizer states: the same at %zu draws; 2000 particle effects ask the shared cache %d times, before %d\n", draws, asked, asked_before);
}
