#include "stdafx.h"
#pragma hdrstop

#include <thread>

#include "SoundRender_Core.h"
#include "SoundRender_Source.h"
#include "SoundRender_Ahead.h"

extern int ov_seek_func(void* datasource, s64 offset, int whence);
extern size_t ov_read_func(void* ptr, size_t size, size_t nmemb, void* datasource);
extern int ov_close_func(void* datasource);
extern long ov_tell_func(void* datasource);

CSoundRender_Ahead::CSoundRender_Ahead(CSoundRender_Source* _source, u32 _line_size, xr_vector<u32>& missing) :
	source(_source), line_size(_line_size)
{
	lines.swap(missing);
}

CSoundRender_Ahead::~CSoundRender_Ahead()
{
	close();
}

void CSoundRender_Ahead::work()
{
	u32 expected = st_waiting;
	if (!state.compare_exchange_strong(expected, st_working, std::memory_order_acquire))
		return;

	PROF_EVENT("Sound: open and decode ahead", PROF_CAT(Audio));
	ov_callbacks ovc = {ov_read_func, ov_seek_func, ov_close_func, ov_tell_func};
	wave = FS.r_open(source->pname.c_str());
	if (wave && (!wave->length() || ov_open_callbacks(wave, &ovf, NULL, 0, ovc) < 0))
		FS.r_close(wave); // the target opens it again and reports the error as always

	if (wave)
	{
		data.resize(lines.size() * line_size);
		for (u32 it = 0; it < lines.size(); it++)
			source->decompress_to(lines[it], &ovf, &data[it * line_size]);
	}
	else
		lines.clear();
	state.store(st_ready, std::memory_order_release);
}

bool CSoundRender_Ahead::ready()
{
	u32 now = st_waiting;
	if (state.compare_exchange_strong(now, st_cancelled, std::memory_order_acquire))
		return false;
	// A worker is on it: the rest of its work is less than doing all of it again
	while (now == st_working)
	{
		std::this_thread::yield();
		now = state.load(std::memory_order_acquire);
	}
	return now == st_ready;
}

bool CSoundRender_Ahead::take(CSoundRender_Source* from, u32 line, void* dest)
{
	if (from != source || !ready())
		return false;
	for (u32 it = 0; it < lines.size(); it++)
	{
		if (lines[it] != line)
			continue;
		CopyMemory(dest, &data[it * line_size], line_size);
		return true;
	}
	return false;
}

void CSoundRender_Ahead::release_lines()
{
	xr_vector<u32>().swap(lines);
	xr_vector<u8>().swap(data);
}

void CSoundRender_Ahead::close()
{
	if (!wave)
		return;
	ov_clear(&ovf);
	FS.r_close(wave);
	wave = nullptr;
}
