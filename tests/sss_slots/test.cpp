// The eight light slots of CRenderTarget::phase_ssfx_sss_ext (code taken from the source) while lights come, move and are
// destroyed: a slot must never keep a destroyed light. AddressSanitizer reports the read.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <random>
#include <unordered_set>
#include <vector>
typedef uint32_t u32; typedef uint8_t u8; typedef int8_t s8;
template <class T> using xr_vector = std::vector<T>;
template <class T> using xr_unordered_flat_set = std::unordered_set<T>;
struct Fvector { float x, y, z; float distance_to(const Fvector& o) const { return std::sqrt((x-o.x)*(x-o.x)+(y-o.y)*(y-o.y)+(z-o.z)*(z-o.z)); } };
struct Fvector4 { float x, y, z, w; void set(float a, float b, float c, float d) { x=a; y=b; z=c; w=d; } };
struct View { void transform_tiny(Fvector& d, const Fvector& s) const { d = s; } };
struct { u32 dwFrame = 1; Fvector vCameraPosition{0,0,0}; View mView; } Device;
struct IRender_Light { enum { POINT = 1, SPOT = 2, OMNIPART = 3 }; };
float clampr(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
Fvector4 ps_ssfx_sss{0, 0, 0, 1};
int ps_r2_shadow_omnipart_vischeck = 1;
struct light;
struct Delegate { std::function<void(light*)> f; void bind(void (*g)(light*)) { f = g; } void clear() { f = nullptr; } };
struct light
{
	struct { u32 type; bool bActive; } flags{IRender_Light::SPOT, true};
	struct { bool visible; } vis{true};
	Fvector position{}; float range = 10, distance = 0, distance_lpos = 0;
	light *m_parent = nullptr, *omipart_parent = nullptr, *omnipart[6] = {};
	int omnipart_num = 0; s8 sss_id = -1, sss_priority = 0; bool sss_refresh = false; Delegate sss_on_light_destroy;
	~light() { for (light* p : omnipart) delete p; if (sss_on_light_destroy.f) sss_on_light_destroy.f(this); }
};
struct light_Package { xr_vector<light*> v_shadowed; };
#include "sort.inc"
u32 used_slots;
void slots(light_Package& LP, Fvector4* Lights_Array)
{
#include "statics.inc"
	{
#include "body.inc"
	used_slots = 0;
	for (light* l : LightSlot) used_slots += l != nullptr;
}
int main()
{
	std::mt19937 rnd(7); auto r = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rnd); };
	std::vector<light*> all; u32 full = 0, gone = 0;
	for (int frame = 0; frame < 60000; ++frame, ++Device.dwFrame)
	{
		while (all.size() < 24)
		{
			light* l = new light; l->position = {r(-15, 15), 0, r(-15, 15)}; l->range = r(4, 14);
			if (rnd() % 2) // an omni light: six parts
			{
				l->flags.type = IRender_Light::POINT;
				for (int f = 0; f < 6; ++f)
				{
					light* p = l->omnipart[f] = new light; p->flags.type = IRender_Light::OMNIPART; p->m_parent = l; p->omnipart_num = f;
					p->omipart_parent = l->omnipart[0]; p->position = l->position; p->range = l->range;
				}
			}
			all.push_back(l);
		}
		light_Package LP;
		for (light* l : all)
		{
			l->position.x += r(-.5f, .5f);
			if (!l->omnipart[0]) { l->distance = l->position.distance_to(Device.vCameraPosition); LP.v_shadowed.push_back(l); continue; }
			for (light* p : l->omnipart) { p->position = l->position; p->distance = p->position.distance_to(Device.vCameraPosition); p->vis.visible = rnd() % 4 != 0; LP.v_shadowed.push_back(p); }
		}
		Fvector4 out[8]; slots(LP, out); full += used_slots == 8;
		if (rnd() % 3 == 0) { size_t i = rnd() % all.size(); delete all[i]; all.erase(all.begin() + i); ++gone; }
	}
	for (light* l : all) delete l;
	printf("60000 frames, all eight slots taken in %u, %u lights destroyed: no destroyed light in a slot\n", full, gone);
	return full < 1000;
}
