#include "stdafx.h"
#include "r4.h"
#include "../xrRender/ResourceManager.h"
#include "../xrRender/fbasicvisual.h"
#include "../xrRender/SkinOnce.h"
#include "../../xrEngine/fmesh.h"
#include "../../xrEngine/xrLevel.h"
#include "../../xrEngine/x_ray.h"
#include "../../xrEngine/IGame_Persistent.h"
#include "../../xrCore/stream_reader.h"
#include "../../xrCore/load_times.h"

#include "../xrRender/dxRenderDeviceRender.h"

#include "../xrRenderDX10/dx10BufferUtils.h"
#include "../xrRenderDX10/3DFluid/dx103DFluidVolume.h"

#include "../xrRender/FHierrarhyVisual.h"
#include "../../xrEngine/SkeletonMotions.h" // g_pMotionsContainer

#pragma warning(push)
#pragma warning(disable:4995)
#include <malloc.h>
#pragma warning(pop)

#include "r4_original_vb.h"
#include "r4_original_vb.inl"

void CRender::level_Load(IReader* fs)
{
	disarm_road_pilot();
    // demonized: Hack, disallow mt render before level loading, shitty fix for occasional crashes
	set_mt_render_allowed(false);
	R_ASSERT(0!=g_pGameLevel);
	R_ASSERT(!b_loaded);

	// r__models_idle_levels counts levels, not loads
	Models->LevelBegin(g_pGameLevel->name().c_str());

	// Begin
	pApp->LoadBegin();
	dxRenderDeviceRender::Instance().Resources->DeferredLoad(TRUE);
	IReader* chunk;

	// Shaders
	//	g_pGamePersistent->LoadTitle		("st_loading_shaders");
	g_pGamePersistent->LoadTitle();
	{
		load_times::step time("shaders of the level");
		chunk = fs->open_chunk(fsL_SHADERS);
		R_ASSERT2(chunk, "Level doesn't builded correctly.");
		u32 count = chunk->r_u32();
		Shaders.resize(count);
		for (u32 i = 0; i < count; i++) // skip first shader as "reserved" one
		{
			string512 n_sh, n_tlist;
			LPCSTR n = LPCSTR(chunk->pointer());
			chunk->skip_stringZ();
			if (0 == n[0]) continue;
			xr_strcpy(n_sh, n);
			LPSTR delim = strchr(n_sh, '/');
			*delim = 0;
			xr_strcpy(n_tlist, delim + 1);
			Shaders[i] = dxRenderDeviceRender::Instance().Resources->Create(n_sh, n_tlist);
		}
		chunk->close();
	}

	// Components
	Wallmarks = xr_new<CWallmarksEngine>();
	Details = xr_new<CDetailManager>();

	if (!g_dedicated_server)
	{
		// VB,IB,SWI
		//		g_pGamePersistent->LoadTitle("st_loading_geometry");
		g_pGamePersistent->LoadTitle();
		{
			load_times::step time("geometry (level.geom)");
            const bool owned = g_pGameLevel->HasWm14WallIntactPreview();
            CStreamReader* geom = owned ? g_pGameLevel->OpenWm14WallIntactGeometry(false) :
                FS.rs_open("$level$", "level.geom");
			R_ASSERT2(geom, "level.geom");
			rsg_original_vb::prepare(fs, geom);
			LoadBuffers(geom,FALSE);
			LoadSWIs(geom);
            if (owned) geom->close();
            else FS.r_close(geom);

			// A level may bring more geometry in level.geom2, level.geom3 and so on, each built like level.geom
			// (its own VB, IB and, if it likes, SWI chunks). Their buffers and windows are numbered on behind
			// those of the file before, which is how the visuals of such a level name them. A level without
			// these files loads as it always did.
			for (u32 n = 2; !owned; ++n)
			{
				string64 name;
				xr_sprintf(name, sizeof(name), "level.geom%u", n);
				if (!FS.exist("$level$", name))
					break;
				CStreamReader* more = FS.rs_open("$level$", name);
				if (!more)
					break;
				Msg("* [Loading geometry] %s", name);
				LoadBuffers(more, FALSE, TRUE);
				LoadSWIs(more, TRUE);
				FS.r_close(more);
			}
		}

		//...and alternate/fast geometry
		{
			load_times::step time("fast geometry (level.geomx)");
            const bool owned = g_pGameLevel->HasWm14WallIntactPreview();
            CStreamReader* geom = owned ? g_pGameLevel->OpenWm14WallIntactGeometry(true) :
                FS.rs_open("$level$", "level.geomx");
			R_ASSERT2(geom, "level.geomX");
			LoadBuffers(geom,TRUE);
            if (owned) geom->close();
            else FS.r_close(geom);

			// the same for level.geomx2, level.geomx3 ...
			for (u32 n = 2; !owned; ++n)
			{
				string64 name;
				xr_sprintf(name, sizeof(name), "level.geomx%u", n);
				if (!FS.exist("$level$", name))
					break;
				CStreamReader* more = FS.rs_open("$level$", name);
				if (!more)
					break;
				Msg("* [Loading geometry] %s", name);
				LoadBuffers(more, TRUE, TRUE);
				FS.r_close(more);
			}
		}

		// Visuals
		//		g_pGamePersistent->LoadTitle("st_loading_spatial_db");
		g_pGamePersistent->LoadTitle();
		{
			load_times::step time("visuals");
			chunk = fs->open_chunk(fsL_VISUALS);
			LoadVisuals(chunk);
			chunk->close();
		}

		// Details
		//		g_pGamePersistent->LoadTitle("st_loading_details");
		g_pGamePersistent->LoadTitle();
		{
			load_times::step time("grass (level.details)");
			Details->Load();
		}

		// Create Water Shader & Terrain height data
        if (RImplementation.o.ssfx_water)
            Target->s_ssfx_water.create("ssfx_water");

        if (RImplementation.o.ssfx_terrain)
        {
            UpdateSSFXTerrain_Textures = true;
            Target->s_ssfx_terrain.create(Target->b_ssfx_terrain, "ssfx_terrain_build");
        }
	}

	// Sectors
	//	g_pGamePersistent->LoadTitle("st_loading_sectors_portals");
	g_pGamePersistent->LoadTitle();
	{
		load_times::step time("sectors and portals");
		LoadSectors(fs);
	}

	// 3D Fluid
	{
		load_times::step time("3D fluid");
		Load3DFluid();
	}

	// HOM
	{
		load_times::step time("occlusion (level.hom)");
		HOM.Load();
	}

	// Lights
	// pApp->LoadTitle			("Loading lights...");
	{
		load_times::step time("lights");
		LoadLights(fs);
	}

	// End
	if (!g_dedicated_server && g_pGameLevel->ObjectSpace.GetStaticModel()->is_junction())
		load_junction_materials();
#ifdef RSG_TEST // hard-wired 4-cell LOD and its check
	if (!g_dedicated_server && Core.ParamsData.test(ECoreParams::rsg_portable_r4_check))
		check_portable_terrain_conversion();
	if (!g_dedicated_server && (Core.ParamsData.test(ECoreParams::rsg_portable_r4_lod) ||
		Core.ParamsData.test(ECoreParams::rsg_portable_r4_lod_async)))
		load_portable_lod();
#endif
	pApp->LoadEnd();

	// signal loaded
	b_loaded = TRUE;
}

namespace tex_streaming { void clear(); }
extern xr_task_group textures_load_tasks;

// r__models_idle_levels. Called at the end of level_Unload(), the one place where this is safe: the level's
// objects are gone and the pool is emptied (CLevel::remove_objects), the thread that reads models ahead has
// ended with the level (~CLevel waits for it), the tasks of the frame have ended (~IGame_Level waits for
// them), and r__clear_models_on_unload has always deleted base models right here. During the game or after
// the next level's objects are made, another thread could find a texture or motion in the moment it dies.
// So a model that the next level wants at once is read again on its loading screen if the last
// r__models_idle_levels levels had no use for it; one that appears later comes through spawn_files_ahead.
// One line in the log per level, also with 0, where it shows what is held without a user.
static void give_up_idle_models(CModelPool* Models)
{
	CResourceManager* resources = dxRenderDeviceRender::Instance().Resources;
	const float MB = 1.f / (1024.f * 1024.f);
	CTimer timer;
	timer.Start();

	u32 textures_before = 0, textures_after = 0, motions_unused = 0, shared_unused = 0;
	u64 texture_bytes_before = 0, texture_bytes_after = 0;
	size_t motions_unused_bytes = 0, shared_unused_bytes = 0;
	resources->_GetTexturesTotal(textures_before, texture_bytes_before);
	const size_t motions_before = g_pMotionsContainer->mem_usage(&motions_unused, &motions_unused_bytes);
	const size_t shared_before = g_pSharedMemoryContainer->mem_usage(&shared_unused, &shared_unused_bytes);

	const u32 idle_levels = u32(ps_r__models_idle_levels);
	CModelPool::idle_stats stats;
	if (idle_levels)
	{
		// A texture job holds its texture without a reference
		textures_load_tasks.wait();
		Models->GiveUpIdle(idle_levels, stats);
		// Both only give up what nobody holds, and nothing docks now
		g_pMotionsContainer->clean(false);
		g_pSharedMemoryContainer->clean();
	}
	else
		Models->GiveUpIdle(0, stats); // counts only

	resources->_GetTexturesTotal(textures_after, texture_bytes_after);
	const size_t motions_after = g_pMotionsContainer->mem_usage();
	const size_t shared_after = g_pSharedMemoryContainer->mem_usage();
	Msg("* models idle: gave up %u of %u bases (%u without a user), motions %.1f -> %.1f MB, shared memory %.1f -> %.1f MB, "
		"textures %u -> %u, %.1f -> %.1f MB; without a holder before: motions %u, %.1f MB, shared memory %u, %.1f MB; %u ms",
		stats.given_up, stats.bases, stats.unused,
		float(motions_before) * MB, float(motions_after) * MB, float(shared_before) * MB, float(shared_after) * MB,
		textures_before, textures_after, float(texture_bytes_before) * MB, float(texture_bytes_after) * MB,
		motions_unused, float(motions_unused_bytes) * MB, shared_unused, float(shared_unused_bytes) * MB,
		timer.GetElapsed_ms());
}

void CRender::level_Unload()
{
	disarm_road_pilot();
    // demonized: Hack, disallow mt render before level unloading, shitty fix for occasional crashes
	set_mt_render_allowed(false);
	if (0 == g_pGameLevel) return;
	if (!b_loaded) return;

	release_portable_lod("level_unload", true);
	release_junction_tiles("level_unload");
	for (auto& material : m_junction_materials)
		material.destroy();

	tex_streaming::clear();
	skin_once::release();

	DSGraphPool.reset_all();

	u32 I;

	// HOM
	HOM.Unload();

	//*** Details
	Details->Unload();

	//*** Sectors
	// 1.
	xr_delete(rmPortals);
	pLastSector = 0;
	pOutdoorSector = 0;
	vLastCameraPos.set(0, 0, 0);
	// 2.
	for (I = 0; I < Sectors.size(); I++) xr_delete(Sectors[I]);
	Sectors.clear();
	// 3.
	for (I = 0; I < Portals.size(); I++) xr_delete(Portals[I]);
	Portals.clear();

	//*** Lights
	// Glows.Unload			();
	Lights.Unload();

	//*** Visuals
	for (I = 0; I < Visuals.size(); I++)
	{
		Visuals[I]->Release();
		xr_delete(Visuals[I]);
	}
	Visuals.clear();

	//*** SWI
	for (I = 0; I < SWIs.size(); I++)xr_free(SWIs[I].sw);
	SWIs.clear();

	//*** VB/IB
	rsg_original_vb::unload();
	// the further pieces of split vertex buffers; the first piece of each is released as the entry in nVB / xVB
	for (xr_map<u32, split_vb>::iterator S = nVBsplit.begin(); S != nVBsplit.end(); ++S)
		for (u32 P = 1; P < S->second.pieces.size(); P++) _RELEASE(S->second.pieces[P]);
	for (xr_map<u32, split_vb>::iterator S = xVBsplit.begin(); S != xVBsplit.end(); ++S)
		for (u32 P = 1; P < S->second.pieces.size(); P++) _RELEASE(S->second.pieces[P]);
	nVBsplit.clear();
	xVBsplit.clear();
	for (I = 0; I < nVB.size(); I++) _RELEASE(nVB[I]);
	for (I = 0; I < xVB.size(); I++) _RELEASE(xVB[I]);
	nVB.clear();
	xVB.clear();
	for (I = 0; I < nIB.size(); I++) _RELEASE(nIB[I]);
	for (I = 0; I < xIB.size(); I++) _RELEASE(xIB[I]);
	nIB.clear();
	xIB.clear();
	nDC.clear();
	xDC.clear();

	//*** Components
	xr_delete(Details);
	xr_delete(Wallmarks);

	//*** Shaders
	Shaders.clear_and_free();
	dxRenderDeviceRender::Instance().Resources->ReleasePinnedShaders();

	const bool clearResources = psDeviceFlags2.test(rsClearAllResources);
	if (psDeviceFlags2.test(rsClearModels) || clearResources)
	{
		Models->ClearPool(true);
		Visuals.clear_and_free();
		if (clearResources)
		{
			dxRenderDeviceRender::Instance().Resources->UnloadAllTexturesOnLevelUnload();
			dxRenderDeviceRender::Instance().ResourcesDestroyNecessaryTextures();
			dxRenderDeviceRender::Instance().Resources->Evict();
		}
		dxRenderDeviceRender::Instance().Resources->Dump(false);
		//static int unload_counter = 0;
		//Msg("The Level Unloaded.======================== %d", ++unload_counter);
	}

	give_up_idle_models(Models);

	b_loaded = FALSE;
}

void CRender::LoadBuffers(CStreamReader* base_fs, BOOL _alternative, BOOL _append)
{
	R_ASSERT2(base_fs, "Could not load geometry. File not found.");
	dxRenderDeviceRender::Instance().Resources->Evict();
	//	u32	dwUsage					= D3DUSAGE_WRITEONLY;

	xr_vector<VertexDeclarator>& _DC = _alternative ? xDC : nDC;
	xr_vector<ID3DVertexBuffer*>& _VB = _alternative ? xVB : nVB;
	xr_vector<ID3DIndexBuffer*>& _IB = _alternative ? xIB : nIB;

	// Vertex buffers
	{
		// Use DX9-style declarators
		CStreamReader* fs = base_fs->open_chunk(fsL_VB);
		R_ASSERT2(fs, "Could not load geometry. File 'level.geom?' corrupted.");
		u32 count = fs->r_u32();
		const u32 base = _append ? u32(_VB.size()) : 0; // first number of this file's buffers
		_DC.resize(base + count);
		_VB.resize(base + count);
		u32 bufferSize = (MAXD3DDECLLENGTH + 1) * sizeof(D3DVERTEXELEMENT9);
		D3DVERTEXELEMENT9* dcl = (D3DVERTEXELEMENT9*)_alloca(bufferSize);
		for (u32 n = 0; n < count; n++)
		{
			const u32 i = base + n;
			// decl
			//			D3DVERTEXELEMENT9*	dcl		= (D3DVERTEXELEMENT9*) fs().pointer();
			fs->r(dcl, bufferSize);
			fs->advance(-(int)bufferSize);

			u32 dcl_len = D3DXGetDeclLength(dcl) + 1;
			_DC[i].resize(dcl_len);
			fs->r(_DC[i].begin(), dcl_len * sizeof(D3DVERTEXELEMENT9));

			// count, size
			u32 vCount = fs->r_u32();
			u32 vSize = D3DXGetDeclVertexSize(dcl, 0);
			const u64 vBytes = u64(vCount) * u64(vSize); // the u32 product wraps from 4 GB on
			Msg("* [Loading VB] %d verts, %d Kb", vCount, u32(vBytes / 1024));

			if (!_alternative && !_append && rsg_original_vb::deferred(i))
			{
				_VB[i] = nullptr;
				rsg_original_vb::skip(*fs, i, vCount, vSize);
				continue;
			}
			if (vBytes > u64(vb_split_from_bytes))
			{
				// too large for one D3D11 buffer
				LoadSplitVB(fs, i, vCount, vSize, _alternative);
				continue;
			}

			// Create and fill
			//BYTE*	pData		= 0;
			//R_CHK				(HW.pDevice->CreateVertexBuffer(vCount*vSize,dwUsage,0,D3DPOOL_MANAGED,&_VB[i],0));
			//R_CHK				(_VB[i]->Lock(0,0,(void**)&pData,0));
			//			CopyMemory			(pData,fs().pointer(),vCount*vSize);
			//fs->r				(pData,vCount*vSize);
			//_VB[i]->Unlock		();
			//	TODO: DX10: Check fragmentation.
			//	Check if buffer is less then 2048 kb
			BYTE* pData = xr_alloc_raw<BYTE>(vCount * vSize);
			fs->r(pData, vCount * vSize);
			const HRESULT vb_result = dx10BufferUtils::CreateVertexBuffer(&_VB[i], pData, vCount * vSize);
			xr_free(pData);
			if (FAILED(vb_result))
			{
				// it went on with an empty entry and crashed at the first visual that used it
				Msg("! [Loading VB] vertex buffer %u (%u bytes) was refused by the video driver: 0x%08x", i,
					vCount * vSize, u32(vb_result));
				R_ASSERT2(false, "Cannot create a vertex buffer of the level: out of video memory?");
			}

			//			fs->advance			(vCount*vSize);
		}
		fs->close();
	}

	// Index buffers
	{
		CStreamReader* fs = base_fs->open_chunk(fsL_IB);
		u32 count = fs->r_u32();
		const u32 base = _append ? u32(_IB.size()) : 0;
		_IB.resize(base + count);
		for (u32 n = 0; n < count; n++)
		{
			const u32 i = base + n;
			u32 iCount = fs->r_u32();
			Msg("* [Loading IB] %d indices, %d Kb", iCount, (iCount * 2) / 1024);

			// Create and fill
			//BYTE*	pData		= 0;
			//R_CHK				(HW.pDevice->CreateIndexBuffer(iCount*2,dwUsage,D3DFMT_INDEX16,D3DPOOL_MANAGED,&_IB[i],0));
			//R_CHK				(_IB[i]->Lock(0,0,(void**)&pData,0));
			//			CopyMemory			(pData,fs().pointer(),iCount*2);
			//fs->r				(pData,iCount*2);
			//_IB[i]->Unlock		();

			//	TODO: DX10: Check fragmentation.
			//	Check if buffer is less then 2048 kb
			BYTE* pData = xr_alloc_raw<BYTE>(iCount * 2);
			fs->r(pData, iCount * 2);
			dx10BufferUtils::CreateIndexBuffer(&_IB[i], pData, iCount * 2);
			xr_free(pData);

			//			fs().advance		(iCount*2);
		}
		fs->close();
	}
}

// One vertex buffer of the file as several D3D11 buffers, see split_vb in r4.h. Read and created piece by
// piece, so that never more than one piece is in main memory.
void CRender::LoadSplitVB(CStreamReader* fs, u32 id, u32 vCount, u32 vSize, BOOL _alternative)
{
	xr_vector<ID3DVertexBuffer*>& _VB = _alternative ? xVB : nVB;
	split_vb& S = (_alternative ? xVBsplit : nVBsplit)[id];
	S.piece_verts = u32(vb_piece_bytes) / vSize;
	S.pieces.clear();

	const u32 piece_max = S.piece_verts + u32(vb_piece_overlap);
	BYTE* pData = xr_alloc_raw<BYTE>(piece_max * vSize);
	for (u32 first = 0; first < vCount; first += S.piece_verts)
	{
		const u32 left = vCount - first;
		const u32 count = (left < piece_max) ? left : piece_max;
		fs->r(pData, count * vSize);

		ID3DVertexBuffer* vb = 0;
		const HRESULT result = dx10BufferUtils::CreateVertexBuffer(&vb, pData, count * vSize);
		if (FAILED(result) || !vb)
		{
			Msg("! [Loading VB] piece %u of vertex buffer %u (%u bytes) was refused by the video driver: 0x%08x",
				u32(S.pieces.size()), id, count * vSize, u32(result));
			R_ASSERT2(false, "Cannot create a vertex buffer of the level: out of video memory?");
		}
		S.pieces.push_back(vb);

		// the next piece begins inside this one: go back over what they share
		if (left > S.piece_verts)
			fs->advance64(-s64(u64(count - S.piece_verts) * u64(vSize)));
	}
	xr_free(pData);

	_VB[id] = S.pieces[0];
	Msg("* [Loading VB] vertex buffer %u: %u buffers of up to %u Mb", id, u32(S.pieces.size()),
		u32((u64(piece_max) * vSize) >> 20));
}

void CRender::LoadVisuals(IReader* fs)
{
	IReader* chunk = 0;
	u32 index = 0;
	dxRender_Visual* V = 0;
	ogf_header H;

	while ((chunk = fs->open_chunk(index)) != 0)
	{
		chunk->r_chunk_safe(OGF_HEADER, &H, sizeof(H));
		V = Models->Instance_Create(H.type);
		V->Load(0, chunk, 0);
		Visuals.push_back(V);

		chunk->close();
		index++;
	}
}

void CRender::LoadLights(IReader* fs)
{
	// lights
	Lights.Load(fs);
	Lights.LoadHemi();
}

struct b_portal
{
	u16 sector_front;
	u16 sector_back;
	svector<Fvector, 6> vertices;
};

void CRender::LoadSectors(IReader* fs)
{
	// allocate memory for portals
	u32 size = fs->find_chunk(fsL_PORTALS);
	R_ASSERT(0==size%sizeof(b_portal));
	u32 count = size / sizeof(b_portal);
	Portals.resize(count);
	for (u32 c = 0; c < count; c++)
		Portals[c] = xr_new<CPortal>();

	// load sectors
	IReader* S = fs->open_chunk(fsL_SECTORS);
	for (u32 i = 0; ; i++)
	{
		IReader* P = S->open_chunk(i);
		if (0 == P) break;

		CSector* __S = xr_new<CSector>();
		__S->load(*P);
		Sectors.push_back(__S);

		P->close();
	}
	S->close();

	// load portals
	if (count)
	{
		CDB::Collector CL;
		fs->find_chunk(fsL_PORTALS);
		for (u32 i = 0; i < count; i++)
		{
			b_portal P;
			fs->r(&P, sizeof(P));
			CPortal* __P = (CPortal*)Portals[i];
			__P->Setup(P.vertices.begin(), P.vertices.size(),
			           (CSector*)getSector(P.sector_front),
			           (CSector*)getSector(P.sector_back));
			for (u32 j = 2; j < P.vertices.size(); j++)
				CL.add_face_packed_D(
					P.vertices[0], P.vertices[j - 1], P.vertices[j],
					u32(i)
				);
		}
		if (CL.getTS() < 2)
		{
			Fvector v1, v2, v3;
			v1.set(-20000.f, -20000.f, -20000.f);
			v2.set(-20001.f, -20001.f, -20001.f);
			v3.set(-20002.f, -20002.f, -20002.f);
			CL.add_face_packed_D(v1, v2, v3, 0);
		}

		// build portal model
		rmPortals = xr_new<CDB::MODEL>();
		rmPortals->build(CL.getV(), int(CL.getVS()), CL.getT(), int(CL.getTS()));
	}
	else
	{
		rmPortals = 0;
	}

	// debug
	//	for (int d=0; d<Sectors.size(); d++)
	//		Sectors[d]->DebugDump	();

	pLastSector = 0;

	// Search for default sector - assume "default" or "outdoor" sector is the largest one
	//. hack: need to know real outdoor sector
	CSector* largest_sector = 0;
	float largest_sector_vol = 0;
	for (u32 s = 0; s < Sectors.size(); s++)
	{
		CSector* S = (CSector*)Sectors[s];
		dxRender_Visual* V = S->root();
		float vol = V->vis.box.getvolume();
		if (vol > largest_sector_vol)
		{
			largest_sector_vol = vol;
			largest_sector = S;
		}
	}
	pOutdoorSector = largest_sector;
}

void CRender::LoadSWIs(CStreamReader* base_fs, BOOL _append)
{
	// allocate memory for portals
	if (base_fs->find_chunk(fsL_SWIS))
	{
		CStreamReader* fs = base_fs->open_chunk(fsL_SWIS);
		u32 item_count = fs->r_u32();

		xr_vector<FSlideWindowItem>::iterator it = SWIs.begin();
		xr_vector<FSlideWindowItem>::iterator it_e = SWIs.end();

		if (!_append)
		{
			for (; it != it_e; ++it)
				xr_free((*it).sw);

			SWIs.clear_not_free();
		}

		const u32 base = u32(SWIs.size()); // 0 unless a further file is added
		SWIs.resize(base + item_count);
		for (u32 c = 0; c < item_count; c++)
		{
			FSlideWindowItem& swi = SWIs[base + c];
			swi.reserved[0] = fs->r_u32();
			swi.reserved[1] = fs->r_u32();
			swi.reserved[2] = fs->r_u32();
			swi.reserved[3] = fs->r_u32();
			swi.count = fs->r_u32();
			VERIFY(NULL==swi.sw);
			swi.sw = xr_alloc<FSlideWindow>(swi.count);
			fs->r(swi.sw, sizeof(FSlideWindow) * swi.count);
		}
		fs->close();
	}
}

void CRender::Load3DFluid()
{
	if (!RImplementation.o.volumetricfog)
		return;

	string_path fn_game;
	if (FS.exist(fn_game, "$level$", "level.fog_vol"))
	{
		IReader* F = FS.r_open(fn_game);
		u16 version = F->r_u16();

		if (version == 3)
		{
			u32 cnt = F->r_u32();
			for (u32 i = 0; i < cnt; ++i)
			{
				dx103DFluidVolume* pVolume = xr_new<dx103DFluidVolume>();
				pVolume->Load("", F, 0);

				//	Attach to sector's static geometry
				CSector* pSector = (CSector*)detectSector(pVolume->getVisData().sphere.P);
				//	3DFluid volume must be in render sector
				VERIFY(pSector);

				dxRender_Visual* pRoot = pSector->root();
				//	Sector must have root
				VERIFY(pRoot);
				VERIFY(pRoot->getType() == MT_HIERRARHY);

				((FHierrarhyVisual*)pRoot)->children.push_back(pVolume);
			}
		}

		FS.r_close(F);
	}
}
