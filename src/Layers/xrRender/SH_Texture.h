#ifndef SH_TEXTURE_H
#define SH_TEXTURE_H
#pragma once

#include "../../xrCore/xr_resource.h"
#include <atomic>

class ENGINE_API CAviPlayerCustom;
class CTheoraSurface;
class CGIFAnimationPlayer;
class CBackend;
#ifdef USE_DX11
extern int ps_r4_skies_when_needed;
#endif

class ECORE_API CTexture : public xr_resource_named
{
public:
	//	Since DX10 allows up to 128 unique textures, 
	//	distance between enum values should be at leas 128
	enum ResourceShaderType //	Don't change this since it's hardware-dependent
	{
		rstPixel = 0,
		//	Default texture offset
		rstVertex = D3DVERTEXTEXTURESAMPLER0,
		rstGeometry = rstVertex + 256,
		rstHull = rstGeometry + 256,
		rstDomain = rstHull + 256,
		rstCompute = rstDomain + 256,
		rstInvalid = rstCompute + 256
	};

public:
	void __stdcall apply_load(CBackend& cmd_list, u32 stage);
	void __stdcall apply_theora(CBackend& cmd_list, u32 stage);
	void __stdcall apply_avi(CBackend& cmd_list, u32 stage);
	void __stdcall apply_seq(CBackend& cmd_list, u32 stage);
    void __stdcall apply_gif(CBackend& cmd_list, u32 stage);
	void __stdcall apply_normal(CBackend& cmd_list, u32 stage);
#ifdef USE_DX11
	void set_slice(int slice);
	bool can_bind_async()
	{
		return flags.bLoaded && !flags.bLoading && !flags.bLoadedAsStaging &&
			bind == xr_make_delegate(this, &CTexture::apply_normal);
	}
#endif

	void Preload();
	void Load();
	void PostLoad();
	void Unload(void);
	//	void								Apply			(u32 dwStage);

	void surface_set(ID3DBaseTexture* surf);
	// Adds a reference, which the caller has to release
	ID3DBaseTexture* surface_get();
	// Adds none: for a call that needs the surface only while it runs, like a copy
	IC ID3DBaseTexture* surface_borrow()
	{
		ID3DBaseTexture* const surface = surface_get();
		if (surface) surface->Release(); // the texture keeps its own
		return surface;
	}

	IC BOOL isUser() { return flags.bUser; }
	// The size of the whole texture: a streamed one is loaded whole for good first (callers may rely on it)
	IC u32 get_Width()
	{
#ifdef USE_DX11
		if (m_stream) stream_whole_now();
#endif
		desc_enshure();
		return desc.Width;
	}

	IC u32 get_Height()
	{
#ifdef USE_DX11
		if (m_stream) stream_whole_now();
#endif
		desc_enshure();
		return desc.Height;
	}

#ifdef USE_DX11
	// Texture streaming (r4_tex_stream), see dx10SH_Texture.cpp
	void stream_request();
	void stream_swap_in();
	void stream_evict();
	void stream_whole_now();
	void stream_drop();
#endif

	void video_Sync(u32 _time) { m_play_time = _time; }
	void video_Play(BOOL looped, u32 _time = 0xFFFFFFFF);
	void video_Pause(BOOL state);
	void video_Stop();
	BOOL video_IsPlaying();

	CTexture();
	virtual ~CTexture();

#if defined(USE_DX10) || defined(USE_DX11)
	ID3DShaderResourceView*				get_SRView() {return m_pSRView;}
	void								view_set(ID3DBaseTexture* surf, ID3DShaderResourceView* view);
#endif	//	USE_DX10

private:
	IC void wait_for_loading() const { while (flags.bLoading){SwitchToThread();} }
	IC BOOL desc_valid() { wait_for_loading(); return pSurface==desc_cache; }
	IC void desc_enshure() { wait_for_loading(); if (!desc_valid()) desc_update(); }
	void desc_update();
#if defined(USE_DX10) || defined(USE_DX11)
	void								Apply			(CBackend& cmd_list, u32 dwStage);
	void								ProcessStaging();
	D3D_USAGE							GetUsage();
#endif	//	USE_DX10

	//	Class data
public: //	Public class members (must be encapsulated furthur)
	struct
	{
		u32 bLoaded : 1;
		u32 bLoading : 1;
		u32 bUser : 1;
		u32 seqCycles : 1;
		u32 MemoryUsage; // bytes; a word of its own, 27 bits were too few for a sky of 128 MB
#if defined(USE_DX10) || defined(USE_DX11)
		u32					bLoadedAsStaging: 1;
#endif	//	USE_DX10
	} flags;

#if defined(USE_DX10) || defined(USE_DX11)
	xr_atomic_bool load_queued{false}; // a load task is waiting or running
	xr_atomic_bool load_taken{false}; // a thread is inside Load(), the flags alone cannot decide who
#endif

	xr_atomic_u32 dwLastUsedFrame{0}; // Multiple deferred contexts can bind the same texture.
    // Set by owners that copy the surface instead of applying it, eviction skips these
    bool bNoEvict = false;

	xr_delegate<void(CBackend&, u32)> bind;


	CAviPlayerCustom* pAVI;
	CTheoraSurface* pTheora;
	float m_material;
	shared_str m_bumpmap;

	bool m_is_hot = false;		//--DSR-- HeatVision
	bool m_is_glowing = false;	//--DSR-- SilencerOverheat
	u8 m_mip_skip = 0; // mip levels dropped when loading (texture_lod)
	u32 m_last_used = 0; // Device.dwTimeContinual of the last bind
	bool m_on_demand = false; // only the weather uses it: loaded when it does (r4_skies_when_needed)
	bool waits_for_use() const
	{
#ifdef USE_DX11
		return m_on_demand && ps_r4_skies_when_needed;
#else
		return false;
#endif
	}
#ifdef USE_DX11
	// Texture streaming (r4_tex_stream): loaded small with the level, whole on its first bind
	bool m_stream_eligible = false; // a world texture (set when created)
	u8 m_stream = 0; // 0 not streamed, 1 small, 2 whole one loading, 3 whole
	u8 m_stream_small_skip = 0;
	u8 m_stream_pending_skip = 0;
	u32 m_stream_small_mem = 0;
	u32 m_stream_pending_mem = 0;
	ID3DBaseTexture* m_stream_small = nullptr; // the small version, kept while the whole one is used
	ID3DBaseTexture* m_stream_pending = nullptr; // the whole one, loaded in the background
	std::atomic<bool> m_stream_done{ false }; // the background load finished (m_stream_pending set, may be null)
#endif

	union
	{
		u32 m_play_time; // sync theora time
		u32 seqMSPF; // Sequence data milliseconds per frame
	};

#ifdef USE_DX11
	int curr_slice;
#endif

private:
	ID3DBaseTexture* pSurface;
	// Sequence data
	xr_vector<ID3DBaseTexture*> seqDATA;

	// Description
	ID3DBaseTexture* desc_cache;
	D3D_TEXTURE2D_DESC desc;

    CGIFAnimationPlayer* gifPlayer;

#if defined(USE_DX10) || defined(USE_DX11)
	ID3DShaderResourceView*			m_pSRView;
#ifdef USE_DX11
	ID3DShaderResourceView* srv_all;
	xr_vector<ID3DShaderResourceView*> srv_per_slice;
#endif
	// Sequence view data
	xr_vector<ID3DShaderResourceView*>m_seqSRView;
#endif	//	USE_DX10
};

struct resptrcode_texture : public resptr_base<CTexture>
{
	void create(LPCSTR _name);
	void destroy() { _set(NULL); }
	// No load wait: Preload() set m_bumpmap in _CreateTexture(), Load() only re-stores it if the description changed
	shared_str bump_get() { return _get()->m_bumpmap; }
	bool bump_exist() { return 0!=bump_get().size(); }
};

typedef resptr_core<CTexture, resptrcode_texture>
ref_texture;

#endif
