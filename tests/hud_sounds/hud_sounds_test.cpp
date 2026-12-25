#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <vector>
typedef unsigned u32; typedef unsigned char u8; typedef int BOOL; typedef const char* LPCSTR;
#define TRUE 1
#define FALSE 0
#define ICF inline
#define EPS_S 0.0000001f
#define PROF_EVENT(...)
#define PROF_CAT(...)
#define R_ASSERT(x)
#define R_ASSERT3(x, ...)
#define stricmp strcmp
template <class T> using xr_vector = std::vector<T>;
struct shared_str
{
	std::string s; shared_str() {} shared_str(LPCSTR p) : s(p) {}
	LPCSTR c_str() const { return s.c_str(); }
	bool operator==(LPCSTR p) const { return s == p; }
	bool operator!=(LPCSTR p) const { return s != p; }
};
struct Fvector { float x, y, z; Fvector& set(float a, float b, float c) { x = a; y = b; z = c; return *this; } };
struct CObject; struct CInifile;
enum { sg_SourceType, sm_2D = 1, sm_Looped = 2 };
float psHUDSoundVolume = 1;
struct { int randI(size_t n) { return rand() % int(n); } } Random;

// A sound that is playing; it ends by itself after some frames
struct feedback { bool flat; float at = 0; u32 told = 0; bool is_2D() const { return flat; } };
struct ref_sound
{
	std::shared_ptr<feedback> now;
	feedback* _feedback() { return now.get(); }
	void set_position(const Fvector& p) { now->at = p.x; ++now->told; }
	void play_at_pos(CObject*, const Fvector& p, u32 flags, float) { now.reset(new feedback{bool(flags & sm_2D), p.x}); }
	void play_no_feedback(CObject*, u32 flags, float, Fvector* p, float*, float*, void*) {}
	void set_volume(float) {}
	void set_frequency(float) {}
	void stop() { now.reset(); }
	void destroy() { now.reset(); }
};
#include "HudSound.h"
#include "part.h"

static LPCSTR names[] = {"shot", "reload", "empty", "draw"};
static void fill(HUD_SOUND_COLLECTION_LAYERED& weapon)
{
	for (u32 i = 0; i < 9; ++i)
	{
		weapon.m_sound_items.emplace_back(); HUD_SOUND_COLLECTION& layer = weapon.m_sound_items.back();
		layer.m_alias = names[i % 4]; layer.m_sound_items.resize(1);
		HUD_SOUND_ITEM& item = layer.m_sound_items[0]; item.m_alias = names[i % 4]; item.m_b_exclusive = i % 5 != 0; item.sounds.resize(1 + i % 3);
	}
}
template <class F> static void each(HUD_SOUND_COLLECTION_LAYERED& w, F f) { for (auto& l : w.m_sound_items) for (auto& i : l.m_sound_items) for (auto& s : i.sounds) f(i, s); }

int main()
{
	int bad = 0; u32 playing = 0, skipped = 0; std::mt19937 r(4);
	{
		HUD_SOUND_COLLECTION_LAYERED weapon[2]; fill(weapon[0]); fill(weapon[1]);
		for (u32 frame = 0; frame < 200000; ++frame)
		{
			const u32 what = r() % 40, name = r() % 4, seed = r(); const bool flat = r() % 4 == 0; Fvector at; at.set(float(r() % 1000), 0, 0);
			std::vector<std::pair<float, u32>> state[2];
			for (u32 k = 0; k < 2; ++k)
			{
				g_snd_idle_skip = frame / 5000 % 5 == 4 ? 0 : k; srand(seed); // also changed while sounds play
				HUD_SOUND_COLLECTION_LAYERED& w = weapon[k];
				if (what < 3) w.PlaySound(names[name], at, nullptr, flat, what == 0);
				else if (what == 3) w.StopSound(names[name]);
				else if (what == 4 && name == 0) w.StopAllSounds();
				else if (what == 5) w.SetPosition(names[name], at);
				else if (what < 10) each(w, [&](HUD_SOUND_ITEM&, HUD_SOUND_ITEM::SSnd& s) { if (rand() % 3 == 0) s.snd.now.reset(); }); // at its end
				Fvector moved = at; moved.x += 1;
				skipped += k && g_snd_idle_skip && !w.m_may_play;
				w.UpdateAllSoundsPositions(moved);
				each(w, [&](HUD_SOUND_ITEM& i, HUD_SOUND_ITEM::SSnd& s) { state[k].push_back(s.snd.now ? std::make_pair(s.snd.now->at, s.snd.now->told) : std::make_pair(-1.f, 0u)); state[k].push_back({i.m_activeSnd ? 1.f : 0.f, 0}); playing += k && s.snd.now; });
			}
			bad += state[0] != state[1];
		}
	}
	printf("200000 frames, %u playing sounds, %u walks saved, %d differences\n", playing, skipped, bad);
	bad += !playing || !skipped;
	puts(bad ? "hud_sounds: FAILED" : "hud_sounds: passed");
	return bad != 0;
}
