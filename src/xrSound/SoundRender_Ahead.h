#ifndef SoundRender_AheadH
#define SoundRender_AheadH
#pragma once

#include <atomic>
#include <memory>

class CSoundRender_Source;

// snd_mt_update: the file of a new sound, opened by a worker, and the first cache lines of it decoded there.
// Only the sound task may ask for the result. It takes the job back when no worker has begun it.
class CSoundRender_Ahead
{
	enum : u32 { st_waiting, st_working, st_ready, st_cancelled };

	std::atomic<u32> state{st_waiting};
	CSoundRender_Source* source;
	u32 line_size;
	xr_vector<u32> lines;
	xr_vector<u8> data;

public:
	OggVorbis_File ovf;
	IReader* wave = nullptr;

	CSoundRender_Ahead(CSoundRender_Source* source, u32 line_size, xr_vector<u32>& missing);
	~CSoundRender_Ahead();

	void work(); // on a worker
	bool ready(); // false: nobody has begun it and nobody will
	bool take(CSoundRender_Source* from, u32 line, void* dest);
	void release_lines();
	void close();
};

typedef std::shared_ptr<CSoundRender_Ahead> CSoundRender_AheadPtr;

#endif
