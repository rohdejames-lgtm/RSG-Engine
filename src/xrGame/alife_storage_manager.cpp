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
#include "save_worker.h"
//Alundaio
#ifdef ENGINE_LUA_ALIFE_STORAGE_MANAGER_CALLBACKS
#include "pch_script.h"
#include "../xrCore/load_times.h"
#include "../../xrServerEntities/script_engine.h"
#endif
//-Alundaio

extern XRCORE_API string_path g_bug_report_file;

using namespace ALife;
#ifdef ENGINE_LUA_ALIFE_STORAGE_MANAGER_CALLBACKS
 //Alundaio
#endif

extern string_path g_last_saved_game;

int g_mt_save = 1; // console: mt_save

namespace
{
	// A save once the state of the game lies in memory
	struct save_job
	{
		CMemoryWriter stream;
		disk_files files;
		save_pair<disk_files> pair;
		CALifeStorageManager* owner;
		string_path name, file;           // with extension; with the folder as well
		string_path old_name, old_last;   // of m_save_name and g_last_saved_game
		u32 version, packed;
		bool update_name, beside, partly;
		float ms[6], prepare_ms;          // the time after each step, and before them
		safe_file::result result;

		save_job() : pair(files) {}

		// Any thread. Uses nothing of the game but the memory it was given
		void run()
		{
			CTimer timer;
			timer.Start();
			const u32 source_count = stream.tell();
			packed = rtc_csize(source_count);
			void* data = xr_malloc(packed);
			packed = rtc_compress(data, packed, stream.pointer(), source_count);
			ms[4] = timer.GetElapsed_ms_f();

			const u32 head[3] = {u32(-1), version, source_count};
			const safe_file::part parts[2] = {{head, sizeof(head)}, {data, packed}};
			result = pair.write([&] { return FS.w_replace(file, parts, 2); });
			xr_free(data);
			ms[5] = timer.GetElapsed_ms_f() - ms[4];
		}
	};

	save_job* s_job = nullptr; // on its way
	save_worker s_worker;
	void (*s_report)(bool failed) = nullptr;
	bool s_last_save_failed = false, s_last_save_partly = false, s_crashed = false, s_leaving = false;
	bool s_scripts_write = false; // the scripts have a part of their own in a save, as GAMMA's do
	float s_prepare_ms = 0.f; // of prepare_objects_for_save, for the times in the log
}

void CALifeStorageManager::poll_save()
{
	if (s_job && !s_worker.running())
		finish_save();
}

void CALifeStorageManager::when_saved(void (*report)(bool failed))
{
	if (s_job)
		s_report = report;
	else
		report(s_last_save_failed);
}

bool CALifeStorageManager::last_save_failed()
{
	finish_save();
	return s_last_save_failed;
}

bool CALifeStorageManager::last_save_partly()
{
	return s_last_save_partly;
}

void CALifeStorageManager::save_asked()
{
	finish_save();
	s_last_save_failed = true;
}

void CALifeStorageManager::before_crash_save()
{
	// The older save and the scripts' part set aside are there for the next start if it does not end
	if (s_job && !s_worker.wait_a_while(5000))
		Msg("! The game crashed while it was saving '%s'", s_job->file);
	s_crashed = true;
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
	s_leaving = true; // no scripts, no picture: the level goes
	finish_save();
	s_leaving = false;
	*g_last_saved_game = 0;
}

void CALifeStorageManager::save(LPCSTR save_name_no_check, bool update_name, bool beside_the_game)
{
	PROF_EVENT(PROF_CAT(IO));
	if (!s_crashed)
		finish_save();
	save_job* const job = xr_new<save_job>();
	job->owner = this;
	job->update_name = update_name;
	job->beside = beside_the_game && g_mt_save && !s_crashed;
	job->prepare_ms = s_prepare_ms;
	s_prepare_ms = 0.f;
	CTimer timer;
	timer.Start();

	LPCSTR game_saves_path = FS.get_path("$game_saves$")->m_Path;

	string_path save_name;
	strncpy_s(save_name, sizeof(save_name), save_name_no_check,
	          sizeof(save_name) - 5 - xr_strlen(SAVE_EXTENSION) - xr_strlen(game_saves_path));

	xr_strcpy(job->old_last, g_last_saved_game);
	xr_strcpy(g_last_saved_game, save_name);
	xr_strcpy(job->old_name, m_save_name);
	strconcat(sizeof(m_save_name), m_save_name, save_name, SAVE_EXTENSION);
	xr_strcpy(job->name, m_save_name);
	FS.update_path(job->file, "$game_saves$", m_save_name);
	job->pair.before_scripts(job->file);
	job->partly = false;

	//Alundaio: To get the savegame fname to make our own custom save states
#ifdef ENGINE_LUA_ALIFE_STORAGE_MANAGER_CALLBACKS
	::luabind::functor<void> funct1;
	const unsigned ended_apart = ::luabind::dead_objects::ended_apart;
	::luabind::dead_objects::last_call_failed = false;
	if (ai().script_engine().functor("alife_storage_manager.CALifeStorageManager_before_save", funct1))
		funct1((LPCSTR)m_save_name);
	const bool scripts_failed = ::luabind::dead_objects::last_call_failed;
	disk_files disk;
	s_scripts_write |= save_pair<disk_files>::has_scripts_part(disk, job->file);
	job->pair.after_scripts(scripts_failed, s_scripts_write);
	job->partly = ended_apart != ::luabind::dead_objects::ended_apart;
#endif
	//-Alundaio
	job->ms[0] = timer.GetElapsed_ms_f();

	static u32 last_size = 0; // of the save before this one; else the stream grows to 8 MB in 16 steps, copied each time
	job->stream.reserve(last_size + last_size / 16);
	header().save(job->stream);
	time_manager().save(job->stream);
	spawns().save(job->stream);
	job->ms[1] = timer.GetElapsed_ms_f();
	objects().save(job->stream);
	job->ms[2] = timer.GetElapsed_ms_f();
	registry().save(job->stream);
	last_size = job->stream.size();
	job->ms[3] = timer.GetElapsed_ms_f();
	// Any id written in the long form since this game was started or loaded counts: scripts keep what they once
	// wrote, and it goes from save to save as it is
	job->version = g_wide_ids_written.load() ? ALIFE_VERSION_WIDE_IDS : ALIFE_VERSION;

	// Scripts may have saved from within this save: GAMMA answers an error in them so
	if (!s_crashed)
		finish_save();
	s_job = job;
	if (job->beside)
	{
		s_worker.start([job]
		{
			_initialize_cpu_thread();
			thread_name("X-Ray Save");
			job->run();
		});
		return;
	}
	job->run();
	finish_save();
}

void CALifeStorageManager::finish_save()
{
	if (!s_job)
		return;
	if (!s_crashed)
		s_worker.wait();
	save_job* job = s_job;
	s_job = nullptr; // what is called below may ask or save again

	Msg("* Save times, ms: objects' state %.1f, scripts %.1f, spawns %.1f, objects %.1f, registry %.1f, packing %.1f, file %.1f (%u KB%s)",
	    job->prepare_ms, job->ms[0], job->ms[1] - job->ms[0], job->ms[2] - job->ms[1], job->ms[3] - job->ms[2], job->ms[4], job->ms[5],
	    job->packed / 1024, job->beside ? ", the last two beside the game" : "");

	s_last_save_failed = !safe_file::is_written(job->result);
	s_last_save_partly = job->partly && !s_last_save_failed;
	if (s_last_save_failed)
	{
		const safe_file::result result = job->result;
		Msg("! Game %s is NOT saved, file '%s': %s%s", job->name, job->file,
		    job->pair.scripts_fault() ? job->pair.scripts_fault() :
		    result == safe_file::kept_old ? "disk full or no right to write" :
		    result == safe_file::complete_beside ? "another program holds it; the new save lies beside it as .tmp" :
		    result == safe_file::complete_beside_damaged ? "it was damaged while writing; the new save lies beside it as .tmp" :
		    "it was damaged while writing",
		    job->pair.had_scop() && (result == safe_file::kept_old || result == safe_file::complete_beside) ? "; the older save of this name is as it was" : "");
		xr_strcpy(job->owner->m_save_name, job->old_name);
		xr_strcpy(g_last_saved_game, job->old_last);
	}
	else
	{
		FS.w_replaced(job->file);
		Msg("* Game %s is successfully saved to file '%s'", job->name, job->file);

		//Alundaio: To get the savegame fname to make our own custom save states
#ifdef ENGINE_LUA_ALIFE_STORAGE_MANAGER_CALLBACKS
		::luabind::functor<void> funct2;
		if (!s_leaving && ai().script_engine().functor("alife_storage_manager.CALifeStorageManager_save", funct2))
			funct2((LPCSTR)job->name);
#endif
		//-Alundaio

		if (!job->update_name)
			xr_strcpy(job->owner->m_save_name, job->old_name);
	}
	const bool failed = s_last_save_failed;
	xr_delete(job);

	if (void (*report)(bool) = s_report)
	{
		s_report = nullptr;
		if (!s_leaving)
			report(failed);
	}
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
	load_times::step time("saved game");
	finish_save();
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
		s_scripts_write |= save_pair<disk_files>::has_scripts_part(files, file_name);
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
	save(*game_name, !!net_packet.r_u8(), true);
}

void CALifeStorageManager::prepare_objects_for_save()
{
	PROF_EVENT(PROF_CAT(IO));
	Level().ClientSend(true); // every record as it is now
	Level().ClientSave();
}
