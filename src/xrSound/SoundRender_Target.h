#ifndef SoundRender_TargetH
#define SoundRender_TargetH
#pragma once

#include "SoundRender.h"
#include "SoundRender_Ahead.h"

class CSoundRender_Target
{
protected:
	CSoundRender_Emitter* m_pEmitter;
	BOOL rendering;
public:
	float priority;
protected:
	OggVorbis_File ovf;
	IReader* wave;
	CSoundRender_AheadPtr opened; // snd_mt_update: a worker opened the file, used in place of ovf and wave
	void attach();
	void attach_opened();
	void dettach();
public:
	OggVorbis_File* get_data()
	{
		if (opened) return &opened->ovf;
		if (!wave) attach();
		return &ovf;
	}

public:
	CSoundRender_Target();
	virtual ~CSoundRender_Target();

	CSoundRender_Emitter* get_emitter() const { return m_pEmitter; }
	BOOL get_Rendering() const { return rendering; }

	virtual BOOL _initialize() =0;
	virtual void _destroy() =0;
	virtual void _restart() =0;

	virtual void start(CSoundRender_Emitter* E) =0;
	virtual void render() =0;
	virtual void rewind() =0;
	virtual void stop() =0;
	virtual void update() =0;
	virtual void fill_parameters() =0;
};
#endif
