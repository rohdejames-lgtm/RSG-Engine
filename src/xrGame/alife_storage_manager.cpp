////////////////////////////////////////////////////////////////////////////
//	Module 		: alife_storage_manager.cpp
//	Created 	: 25.12.2002
//  Modified 	: 12.05.2004
//	Author		: Dmitriy Iassenev
//	Description : ALife Simulator storage manager
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "alife_storage_manager.h"
#include "alife_simulator_header.h"
#include "alife_time_manager.h"
#include "alife_spawn_registry.h"
#include "alife_object_registry.h"
#include "alife_graph_registry.h"
#include "alife_group_registry.h"
#include "alife_registry_container.h"
#include "xrserver.h"
#include "level.h"
#include "../xrEngine/x_ray.h"
#include "saved_game_wrapper.h"
#include "string_table.h"
#include "../xrEngine/igame_persistent.h"
#include "autosave_manager.h"
#include "UIGameCustom.h"
#include "ui/UIStatic.h"
#include "../xrCore/disk_files.h"
#include "save_pair.h"
//Alundaio
#ifdef ENGINE_LUA_ALIFE_STORAGE_MANAGER_CALLBACKS
#include "pch_script.h"
#include "../../xrServerEntities/script_engine.h"
#endif
//-Alundaio

extern XRCORE_API string_path g_bug_report_file;

using namespace ALife;
#ifdef ENGINE_LUA_ALIFE_STORAGE_MANAGER_CALLBACKS
 //Alundaio
#endif

extern string_path g_last_saved_game;

static bool s_last_save_failed = false;
static float s_prepare_ms = 0.f; // of prepare_objects_for_save, for the times save() logs

bool CALifeStorageManager::last_save_failed()
{
	return s_last_save_failed;
}

void CALifeStorageManager::show_save_text(LPCSTR text, LPCSTR save_name)
{
	StaticDrawableWrapper* place = CurrentGameUI() ? CurrentGameUI()->AddCustomStatic("game_saved", true) : nullptr;
	if (!place)
		return;
	string1024 line;
	place->wnd()->TextItemControl()->SetText(strconcat(sizeof(line), line, text, ": ", save_name));
}

CALifeStorageManager::~CALifeStorageManager()
{
	*g_last_saved_game = 0;
}

void CALifeStorageManager::save(LPCSTR save_name_no_check, bool update_name)
{
	PROF_EVENT(PROF_CAT(IO));
	CTimer timer;
	timer.Start();
	float ms[6]; // the time after each step

	LPCSTR game_saves_path = FS.get_path("$game_saves$")->m_Path;

	string_path save_name;
	strncpy_s(save_name, sizeof(save_name), save_name_no_check,
	          sizeof(save_name) - 5 - xr_strlen(SAVE_EXTENSION) - xr_strlen(game_saves_path));

	string_path last_saved_game;
	xr_strcpy(last_saved_game, g_last_saved_game);
	xr_strcpy(g_last_saved_game, save_name);

	string_path save;
	xr_strcpy(save, m_save_name);
	if (save_name)
	{
		strconcat(sizeof(m_save_name), m_save_name, save_name, SAVE_EXTENSION);
	}
	else
	{
		if (!xr_strlen(m_save_name))
		{
			Log("There is no file name specified!");
			return;
		}
	}

	string_path temp;
	FS.update_path(temp, "$game_saves$", m_save_name);
	disk_files files;
	save_pair<disk_files> pair(files);
	pair.before_scripts(temp);

	//Alundaio: To get the savegame fname to make our own custom save states
#ifdef ENGINE_LUA_ALIFE_STORAGE_MANAGER_CALLBACKS
	::luabind::functor<void> funct1;
	if (ai().script_engine().functor("alife_storage_manager.CALifeStorageManager_before_save", funct1))
		funct1((LPCSTR)m_save_name);
#endif
	//-Alundaio
	ms[0] = timer.GetElapsed_ms_f();

	u32 source_count;
	u32 dest_count;
	void* dest_data;
	{
		CMemoryWriter stream;
		header().save(stream);
		time_manager().save(stream);
		spawns().save(stream);
		ms[1] = timer.GetElapsed_ms_f();
		objects().save(stream);
		ms[2] = timer.GetElapsed_ms_f();
		registry().save(stream);
		ms[3] = timer.GetElapsed_ms_f();

		source_count = stream.tell();
		void* source_data = stream.pointer();
		dest_count = rtc_csize(source_count);
		dest_data = xr_malloc(dest_count);
		dest_count = rtc_compress(dest_data, dest_count, source_data, source_count);
		ms[4] = timer.GetElapsed_ms_f();
	}

	// Any id written in the long form since this game was started or loaded counts: scripts keep what they once
	// wrote, and it goes from save to save as it is
	const u32 head[3] = {u32(-1), u32(g_wide_ids_written.load() ? ALIFE_VERSION_WIDE_IDS : ALIFE_VERSION), source_count};
	const safe_file::part parts[2] = {{head, sizeof(head)}, {dest_data, dest_count}};
	const safe_file::result result = pair.write([&] { return FS.w_replace(temp, parts, 2); });
	xr_free(dest_data);
	ms[5] = timer.GetElapsed_ms_f();
	Msg("* Save times, ms: objects' state %.1f, scripts %.1f, spawns %.1f, objects %.1f, registry %.1f, packing %.1f, file %.1f (%u KB)",
	    s_prepare_ms, ms[0], ms[1] - ms[0], ms[2] - ms[1], ms[3] - ms[2], ms[4] - ms[3], ms[5] - ms[4], dest_count / 1024);
	s_prepare_ms = 0.f;

	s_last_save_failed = !safe_file::is_written(result);
	if (s_last_save_failed)
	{
		Msg("! Game %s is NOT saved, file '%s': %s%s", m_save_name, temp,
		    pair.scripts_fault() ? pair.scripts_fault() :
		    result == safe_file::kept_old ? "disk full or no right to write" :
		    result == safe_file::complete_beside ? "another program holds it; the new save lies beside it as .tmp" :
		    result == safe_file::complete_beside_damaged ? "it was damaged while writing; the new save lies beside it as .tmp" :
		    "it was damaged while writing",
		    pair.had_scop() && (result == safe_file::kept_old || result == safe_file::complete_beside) ? "; the older save of this name is as it was" : "");
		xr_strcpy(m_save_name, save);
		xr_strcpy(g_last_saved_game, last_saved_game);
		return;
	}
#ifdef DEBUG
	Msg							("* Game %s is successfully saved to file '%s' (%d bytes compressed to %d)",m_save_name,temp,source_count,dest_count + 4);
#else // DEBUG
	Msg("* Game %s is successfully saved to file '%s'", m_save_name, temp);
#endif // DEBUG

	//Alundaio: To get the savegame fname to make our own custom save states
#ifdef ENGINE_LUA_ALIFE_STORAGE_MANAGER_CALLBACKS
	::luabind::functor<void> funct2;
	if (ai().script_engine().functor("alife_storage_manager.CALifeStorageManager_save", funct2))
		funct2((LPCSTR)m_save_name);
#endif
	//-Alundaio

	if (!update_name)
		xr_strcpy(m_save_name, save);
}

void CALifeStorageManager::load(void* buffer, const u32& buffer_size, LPCSTR file_name)
{
	//Alundaio: So we can get the fname to make our own custom save states
#ifdef ENGINE_LUA_ALIFE_STORAGE_MANAGER_CALLBACKS
	::luabind::functor<void> funct;
	if (ai().script_engine().functor("alife_storage_manager.CALifeStorageManager_load", funct))
		funct(file_name);
#endif
	//-Alundaio

	IReader source(buffer, buffer_size);
	header().load(source);
	time_manager().load(source);
	spawns().load(source, file_name);
	graph().on_load();
	objects().load(source);
	spawns().remap_legacy(objects().objects());

	VERIFY(can_register_objects());
	can_register_objects(false);
	CALifeObjectRegistry::OBJECT_REGISTRY::iterator B = objects().objects().begin();
	CALifeObjectRegistry::OBJECT_REGISTRY::iterator E = objects().objects().end();
	CALifeObjectRegistry::OBJECT_REGISTRY::iterator I;
	for (I = B; I != E; ++I)
	{
		ALife::_OBJECT_ID id = (*I).second->ID;
		(*I).second->ID = server().PerformIDgen(id);
		VERIFY(id == (*I).second->ID);
		register_object((*I).second, false);
	}

	registry().load(source);

	can_register_objects(true);

	for (I = B; I != E; ++I)
		(*I).second->on_register();

	if (!g_pGameLevel)
		return;

	Level().autosave_manager().on_game_loaded();
}

bool CALifeStorageManager::load(LPCSTR save_name_no_check)
{
	PROF_EVENT("CALifeStorageManager::load", PROF_CAT(IO));
	LPCSTR game_saves_path = FS.get_path("$game_saves$")->m_Path;

	string_path save_name;
	strncpy_s(save_name, sizeof(save_name), save_name_no_check,
	          sizeof(save_name) - 5 - xr_strlen(SAVE_EXTENSION) - xr_strlen(game_saves_path));

	CTimer timer;
	timer.Start();

	string_path save;
	xr_strcpy(save, m_save_name);
	if (!save_name)
	{
		if (!xr_strlen(m_save_name))
			R_ASSERT2(false, "There is no file name specified!");
	}
	else
	{
		strconcat(sizeof(m_save_name), m_save_name, save_name, SAVE_EXTENSION);
	}
	string_path file_name;
	FS.update_path(file_name, "$game_saves$", m_save_name);

	{
		// Of all names: once a game is loaded, scripts give autosaves other names
		disk_files files;
		string_path folder;
		FS.update_path(folder, "$game_saves$", "");
		if (save_pair<disk_files>::recover(files, folder)) // scripts look for the files in the list of FS
		{
			FS.get_path("$game_saves$")->m_Flags.set(FS_Path::flNeedRescan, TRUE);
			FS.m_Flags.set(CLocatorAPI::flNeedCheck, TRUE);
			FS.rescan_pathes();
			FS.m_Flags.set(CLocatorAPI::flNeedCheck, FALSE);
		}
	}

	xr_strcpy(g_last_saved_game, save_name);
	xr_strcpy(g_bug_report_file, file_name);

	IReader* stream;
	stream = FS.r_open(file_name);
	if (!stream)
	{
		Msg("* Cannot find saved game %s", file_name);
		xr_strcpy(m_save_name, save);
		return (false);
	}

	CHECK_OR_EXIT(CSavedGameWrapper::valid_saved_game(*stream),
	              make_string("%s\nSaved game version mismatch or saved game is corrupted",file_name));
	stream->seek(sizeof(u32));
	const bool wide_ids = stream->r_u32() == ALIFE_VERSION_WIDE_IDS;
	/*
		string512					temp;
		strconcat					(sizeof(temp),temp,CStringTable().translate("st_loading_saved_game").c_str()," \"",save_name,SAVE_EXTENSION,"\"");
		g_pGamePersistent->LoadTitle(temp);
	*/
	g_pGamePersistent->LoadTitle();

	unload();
	reload(m_section);
	g_wide_ids_written = wide_ids ? 1 : 0;

	u32 source_count = stream->r_u32();
	void* source_data = xr_malloc(source_count);
	rtc_decompress(source_data, source_count, stream->pointer(), stream->length() - 3 * sizeof(u32));
	FS.r_close(stream);
	load(source_data, source_count, file_name);
	xr_free(source_data);

	groups().on_after_game_load();

	VERIFY(graph().actor());

	Msg("* Game %s is successfully loaded from file '%s' (%.3fs)", save_name, file_name, timer.GetElapsed_sec());
	Msg("* %u game objects, %u object ids left%s", u32(objects().objects().size()), server().free_id_count(), wide_ids ? ", ids beyond 65535 in the save" : "");

	return (true);
}

void CALifeStorageManager::save(NET_Packet& net_packet)
{
	PROF_EVENT(PROF_CAT(IO));
	CTimer timer;
	timer.Start();
	prepare_objects_for_save();
	s_prepare_ms = timer.GetElapsed_ms_f();

	shared_str game_name;
	net_packet.r_stringZ(game_name);
	save(*game_name, !!net_packet.r_u8());
}

void CALifeStorageManager::prepare_objects_for_save()
{
	PROF_EVENT(PROF_CAT(IO));
	Level().ClientSend();
	Level().ClientSave();
}
