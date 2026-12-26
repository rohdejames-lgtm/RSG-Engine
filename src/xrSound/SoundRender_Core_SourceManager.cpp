#include "stdafx.h"
#pragma hdrstop

#include "SoundRender_Core.h"
#include "SoundRender_Source.h"
#include "../xrCore/ScopeLock.hpp"
#include "../xrCore/rare_costs.h"
#include "../xrCore/frame_loads.h"

CSoundRender_Source* CSoundRender_Core::i_create_source(LPCSTR name, bool ahead)
{
	// Search
	string256 id;
	xr_strcpy(id, name);
	strlwr(id);
	if (strext(id)) *strext(id) = 0;
	{
		// snd_mt_update: the sound task looks up the next source of a sound with a tail
		xrCriticalSectionGuard guard(&m_sources_lock);
		auto it = s_sources.find(id);
		if (it != s_sources.end())
		{
			return it->second;
		}
	}

	// Load a _new one. Without the lock, so that nobody waits for a file he does not want
	frame_loads::scope loads(frame_loads::sound, id);
	const u64 start = rare_costs::on ? CPU::QPC() : 0;
	CSoundRender_Source* S = xr_new<CSoundRender_Source>();
	// Ahead: a faulty file is no error, the game may never ask for it
	if (!S->load(id, ahead) && ahead)
	{
		xr_delete(S);
		return nullptr;
	}
	if (start)
		rare_costs::add(rare_costs::sound_first_use, CPU::QPC() - start, 1, id);
	CSoundRender_Source* first;
	{
		xrCriticalSectionGuard guard(&m_sources_lock);
		first = s_sources.insert({id, S}).first->second;
	}
	// Another thread was faster with the same file
	if (first != S)
		xr_delete(S);
	return first;
}

void CSoundRender_Core::i_destroy_source(CSoundRender_Source* S)
{
	// No actual destroy at all
}

void CSoundRender_Core::i_create_all_sources()
{
	PROF_EVENT(PROF_CAT(Audio));
	CTimer T;
	T.Start();

	FS_FileSet flist;
	FS.file_list(flist, "$game_sounds$", FS_ListFiles, "*.ogg");
	const size_t sizeBefore = s_sources.size();

	Lock lock;
	const auto processFile = [&](const FS_File& file)
	{
		string256 id;
		xr_strcpy(id, file.name.c_str());

		xr_strlwr(id);
		if (strext(id))
			*strext(id) = 0;

		{
			ScopeLock scope(&lock);
			const auto it = s_sources.find(id);
			if (it != s_sources.end())
				return;
			UNUSED(scope);
		}

		CSoundRender_Source* S = new CSoundRender_Source();
		if (!S->load(id, true))
		{
			delete S;
			return;
		}

		lock.Enter();
		s_sources.insert({ id, S });
		lock.Leave();
	};

	xr_parallel_foreach(flist.begin(), flist.end(), processFile);

	Msg("Finished creating %d sound sources. Duration: %d ms", s_sources.size() - sizeBefore, T.GetElapsed_ms());
}
