#include "stdafx.h"
#include "LevelGameDef.h"
#include "ai_space.h"
#include "script_process.h"
#include "script_engine.h"
#include "script_engine_space.h"
#include "level.h"
#include "rsg_wm14_wall_intact_model_staging.h"
#include "../xrNetServer/NET_Shared.h"
#include "../xrPhysics/iphworld.h"
#include "game_cl_base.h"
#include "game_sv_single.h"
#include "xrGameSpyServer.h"
#include "../xrEngine/x_ray.h"
#include "../xrEngine/gamemtllib.h"
#include "../xrCore/block_ranges.h"
#include "../xrphysics/PhysicsCommon.h"
#include "level_sounds.h"
#include "GamePersistent.h"
#include "../xrEngine/Rain.h"
#include "character_community.h"
#include "character_rank.h"
#include "character_reputation.h"
#include "monster_community.h"
#include "HudManager.h"

extern ENGINE_API bool g_dedicated_server;

bool CLevel::Load_GameSpecific_Before()
{
	// AI space
	//	g_pGamePersistent->LoadTitle		("st_loading_ai_objects");
	g_pGamePersistent->LoadTitle();
	string_path fn_game;

	if (GamePersistent().GameType() == eGameIDSingle && !ai().get_alife() && FS.exist(fn_game, "$level$", "level.ai") &&
		!net_Hosts.empty())
		ai().load(net_SessionName());

	if (!g_dedicated_server && !ai().get_alife() && ai().get_game_graph() && FS.exist(fn_game, "$level$", "level.game"))
	{
		IReader* stream = FS.r_open(fn_game);
		ai().patrol_path_storage_raw(*stream);
		FS.r_close(stream);
	}

	CHARACTER_COMMUNITY::Reset();
	CHARACTER_RANK::Reset();
	CHARACTER_REPUTATION::Reset();
	MONSTER_COMMUNITY::Reset();

	// Read again here, not by whoever asks first: that can be several NPC workers at once.
	CHARACTER_COMMUNITY::Fill();
	CHARACTER_RANK::Fill();
	CHARACTER_REPUTATION::Fill();
	MONSTER_COMMUNITY::Fill();

	return (TRUE);
}

bool CLevel::Load_GameSpecific_After()
{
	R_ASSERT(m_StaticParticles.empty());
	// loading static particles
	string_path fn_game;
	if (FS.exist(fn_game, "$level$", "level.ps_static"))
	{
		IReader* F = FS.r_open(fn_game);

		u32 chunk = 0;
		string256 ref_name;
		Fmatrix transform;
		Fvector zero_vel = {0.f, 0.f, 0.f};
		u32 ver = 0;
		for (IReader* OBJ = F->open_chunk_iterator(chunk); OBJ; OBJ = F->open_chunk_iterator(chunk, OBJ))
		{
			if (chunk == 0)
			{
				if (OBJ->length() == sizeof(u32))
				{
					ver = OBJ->r_u32();
#ifndef MASTER_GOLD
					Msg		("PS new version, %d", ver);
#endif // #ifndef MASTER_GOLD
					continue;
				}
			}
			u16 gametype_usage = 0;
			if (ver > 0)
			{
				gametype_usage = OBJ->r_u16();
			}
			OBJ->r_stringZ(ref_name, sizeof(ref_name));
			OBJ->r(&transform, sizeof(Fmatrix));
			transform.c.y += 0.01f;


			if ((g_pGamePersistent->m_game_params.m_e_game_type & EGameIDs(gametype_usage)) || (ver == 0))
			{
				auto pStaticParticles = Particles::Details::Create(ref_name,FALSE,false);
				pStaticParticles->UpdateParent(transform, zero_vel);
				pStaticParticles->Play(false);
				m_StaticParticles.push_back(pStaticParticles);
			}
		}
		FS.r_close(F);
	}

	if (!g_dedicated_server)
	{
		// loading static sounds
		VERIFY(m_level_sound_manager);
		m_level_sound_manager->Load();

		// loading sound environment
		if (FS.exist(fn_game, "$level$", "level.snd_env"))
		{
			IReader* F = FS.r_open(fn_game);
			::Sound->set_geometry_env(F);
			FS.r_close(F);
		}
		else
		{
			// demonized: reset sound environment if the map doesn't have it, so that the next map won't be using environment of the previous one
			::Sound->set_geometry_env(nullptr);
		}
		// loading SOM
		if (FS.exist(fn_game, "$level$", "level.som"))
		{
			IReader* F = FS.r_open(fn_game);
			::Sound->set_geometry_som(F);
			FS.r_close(F);
		}
		else
		{
			// demonized: same here
			::Sound->set_geometry_som(nullptr);
		}

		// loading random (around player) sounds
		if (pSettings->section_exist("sounds_random"))
		{
			const CInifile::Sect& S = pSettings->r_section("sounds_random");
			Sounds_Random.reserve(S.Data.size());
			for (CInifile::SectCIt I = S.Data.begin(); S.Data.end() != I; ++I)
			{
				Sounds_Random.push_back(ref_sound());
				Sound->create(Sounds_Random.back(), *I->first, st_Effect, sg_SourceType);
			}
			Sounds_Random_dwNextTime = Device.TimerAsync() + 50000;
			Sounds_Random_Enabled = FALSE;
		}

		if (g_pGamePersistent->pEnvironment)
		{
			if (CEffect_Rain* rain = g_pGamePersistent->pEnvironment->eff_Rain)
			{
				rain->InvalidateState();
			}
		}

		if (FS.exist(fn_game, "$level$", "level.fog_vol"))
		{
			IReader* F = FS.r_open(fn_game);
			u16 version = F->r_u16();
			if (version == 2)
			{
				u32 cnt = F->r_u32();

				Fmatrix volume_matrix;
				for (u32 i = 0; i < cnt; ++i)
				{
					F->r(&volume_matrix, sizeof(volume_matrix));
					u32 sub_cnt = F->r_u32();
					for (u32 is = 0; is < sub_cnt; ++is)
					{
						F->r(&volume_matrix, sizeof(volume_matrix));
					}
				}
			}
			FS.r_close(F);
		}
	}

	if (!g_dedicated_server)
	{
		// loading scripts
		ai().script_engine().remove_script_process(ScriptEngine::eScriptProcessorLevel);

		if (pLevel->section_exist("level_scripts") && pLevel->line_exist("level_scripts", "script"))
			ai().script_engine().add_script_process(ScriptEngine::eScriptProcessorLevel,
			                                        xr_new<CScriptProcess>(
				                                        "level", pLevel->r_string("level_scripts", "script")));
		else
			ai().script_engine().add_script_process(ScriptEngine::eScriptProcessorLevel,
			                                        xr_new<CScriptProcess>("level", ""));
	}

	BlockCheatLoad();

	g_pGamePersistent->Environment().SetGameTime(GetEnvironmentGameDayTimeSec(), game->GetEnvironmentGameTimeFactor());

	HUD().SetRenderable(true);

	return TRUE;
}

struct translation_pair
{
	u32 m_id;
	u16 m_index;

	IC translation_pair(u32 id, u16 index)
	{
		m_id = id;
		m_index = index;
	}

	IC bool operator<(const translation_pair& pair) const
	{
		return (m_id < pair.m_id);
	}
};

bool CLevel::LoadWm14WallIntactCollision(const IReader& reader, const wchar_t* wmt, bool sector_zero,
    const unsigned char* overlay, size_t overlay_size, std::optional<CDB::MODEL>* pending_probe) try
{
    if (!Server || physics_world() || smart_cast<xrGameSpyServer*>(Server))
        AbortWm14WallIntactLoad("collision_writer_not_single_player");

    const auto* single_game = smart_cast<game_sv_Single*>(Server->game);
    if (!single_game || single_game->Type() != eGameIDSingle || &single_game->server() != Server ||
        (!psNET_direct_connect && !Server->IsCreatingSinglePlayerGame()))
        AbortWm14WallIntactLoad("collision_writer_not_single_player");

    if (bool(overlay) != bool(pending_probe))
        AbortWm14WallIntactLoad("mounted_crossing_probe_output");

    if (overlay)
    {
        const auto checked = rsg::wm14_wall_intact::CheckMountedCrossing(*this, reader, wmt,
            sector_zero, {overlay, overlay_size}, *pending_probe);
        if (checked.error != rsg::wm14_wall_intact::Error::none)
        {
            Msg("! [WM14-MOUNTED-CROSSING] geometry_error=%u record=%u material_error=%u",
                static_cast<u32>(checked.error), checked.record, static_cast<u32>(checked.material_result.error));
            pending_probe->reset();
            AbortWm14WallIntactLoad("mounted_crossing_preflight");
        }
        Msg("[WM14-MOUNTED-CROSSING] event=private_model_staged");
    }

    rsg::wm14_wall_intact::Staging stage;
    const auto staged = stage.PrepareAfterAssetPinning(*this, reader, wmt, sector_zero);
    if (staged.error != rsg::wm14_wall_intact::Error::none)
    {
        Msg("! [WM14-WALL-INTACT] geometry_error=%u record=%u material_error=%u",
            static_cast<u32>(staged.error), staged.record, static_cast<u32>(staged.material_result.error));
        if (pending_probe)
            pending_probe->reset();
        return false;
    }
    const bool published = stage.PublishForLevelLoad(*this);
    if (!published && pending_probe)
        pending_probe->reset();
    return published;
}
catch (...)
{
    if (pending_probe)
        pending_probe->reset();
    AbortWm14WallIntactLoad("collision_exception");
}

void CLevel::Load_GameSpecific_CFORM(CDB::TRI* tris, u32 count)
{
	typedef xr_vector<translation_pair> ID_INDEX_PAIRS;
	ID_INDEX_PAIRS translator;
	translator.reserve(GMLib.CountMaterial());
	u16 default_id = (u16)GMLib.GetMaterialIdx("default");
	translator.push_back(translation_pair(u32(-1), default_id));

	u16 index = 0, static_mtl_count = 1;
	int max_ID = 0;
	int max_static_ID = 0;
	for (GameMtlIt I = GMLib.FirstMaterial(); GMLib.LastMaterial() != I; ++I, ++index)
	{
		if (!(*I)->Flags.test(SGameMtl::flDynamic))
		{
			++static_mtl_count;
			translator.push_back(translation_pair((*I)->GetID(), index));
			if ((*I)->GetID() > max_static_ID) max_static_ID = (*I)->GetID();
		}
		if ((*I)->GetID() > max_ID) max_ID = (*I)->GetID();
	}
	// Msg("* Material remapping ID: [Max:%d, StaticMax:%d]",max_ID,max_static_ID);
	VERIFY(max_static_ID<0xFFFF);

	// A short list is searched from the front, a long one by halves after sorting: of two materials with one ID the first counts
	if (static_mtl_count >= 128)
		std::sort(translator.begin(), translator.end());

	// TRI::material has 14 bits, so every ID a triangle can hold has its place here
	struct SMaterial
	{
		u16 index;
		u8 known;
		u8 suppress_shadows;
		u8 suppress_wm;
	};
	const u32 id_count = 1 << 14;
	xr_vector<SMaterial> materials(id_count, SMaterial{0, 0, 0, 0});
	for (const translation_pair& pair : translator)
	{
		if (pair.m_id >= id_count || materials[pair.m_id].known)
			continue;
		const SGameMtl* mtl = GMLib.GetMaterialByIdx(pair.m_index);
		SMaterial& material = materials[pair.m_id];
		material.index = pair.m_index;
		material.known = 1;
		material.suppress_shadows = mtl->Flags.is(SGameMtl::flSuppressShadows) ? 1 : 0;
		material.suppress_wm = mtl->Flags.is(SGameMtl::flSuppressWallmarks) ? 1 : 0;
	}

	const SMaterial* const table = materials.data();
	const u32 unknown = xr_change_in_blocks(count, 128 * 1024, [tris, table](const u32 i)
	{
		CDB::TRI& tri = tris[i];
		const SMaterial& material = table[tri.material];
		if (!material.known)
			return false;
		tri.material = material.index;
		tri.suppress_shadows = material.suppress_shadows;
		tri.suppress_wm = material.suppress_wm;
		return true;
	});
	if (unknown != count)
		Debug.fatal(DEBUG_INFO, "Game material '%d' not found", tris[unknown].material);
}

// The paged world names its materials (CDB::world_material)
bool world_material_bits(LPCSTR name, u16& bits)
{
	// Digits only: the id of a material, as the models of the world name theirs
	const bool id = *name && strspn(name, "0123456789") == xr_strlen(name);
	const u16 index = u16((id ? GMLib.GetMaterialItByID(atoi(name)) : GMLib.GetMaterialIt(name)) - GMLib.FirstMaterial());
	if (index >= GMLib.CountMaterial())
		return false;
	const SGameMtl* mtl = GMLib.GetMaterialByIdx(index);
	CDB::TRI tri{};
	tri.material = index;
	tri.suppress_shadows = mtl->Flags.is(SGameMtl::flSuppressShadows) ? 1 : 0;
	tri.suppress_wm = mtl->Flags.is(SGameMtl::flSuppressWallmarks) ? 1 : 0;
	bits = u16(tri.dummy);
	return true;
}

void CLevel::BlockCheatLoad()
{
#ifndef	DEBUG
	if (game && (GameID() != eGameIDSingle)) phTimefactor = 1.f;
#endif
}
