#include "stdafx.h"
#pragma hdrstop

#include ".\soundrender_cache.h"

// Memory is taken in steps of this many bytes: some 75 lines
static const u32 s_commit_step = 1024 * 1024;

CSoundRender_Cache::CSoundRender_Cache()
{
	data = NULL;
	c_storage = NULL;
	c_begin = NULL;
	c_end = NULL;
	_total = 0;
	_line = 0;
	_count = 0;
	_used = 0;
	_committed = 0;
	_stat_hit = 0;
	_stat_miss = 0;
	_all_hits = 0;
	_all_misses = 0;
}

CSoundRender_Cache::~CSoundRender_Cache()
{
}


void CSoundRender_Cache::move2top(cache_line* line)
{
	VERIFY(line);
	if (line == c_begin) return; // already at top

	// track end
	if (line == c_end) c_end = c_end->prev;

	// cut 
	cache_line* prev = line->prev;
	cache_line* next = line->next;
	if (prev) prev->next = next;
	if (next) next->prev = prev;

	push_top(line);
}

void CSoundRender_Cache::push_top(cache_line* line)
{
	// register at top
	line->prev = NULL;
	line->next = c_begin;

	// track begin
	if (c_begin) c_begin->prev = line;
	else c_end = line;
	c_begin = line;

	// internal verify
	VERIFY(c_begin->prev == NULL);
	VERIFY(c_end->next == NULL);
}

bool CSoundRender_Cache::take_new_line()
{
	if (_used == _count) return false;

	const u32 needed = (_used + 1) * _line;
	if (needed > _committed)
	{
		const u32 step = _min(_max(needed - _committed, s_commit_step), _total - _committed);
		if (!VirtualAlloc(data + _committed, step, MEM_COMMIT, PAGE_READWRITE))
		{
			// Windows has no more: go on with the lines there are
			R_ASSERT2(_used, "Out of memory: sound cache");
			Msg("! sound : cache: no memory for more than %d of %d lines", _used, _count);
			_count = _used;
			return false;
		}
		_committed += step;
	}

	cache_line* L = c_storage + _used;
	L->data = data + _used * _line;
	L->loopback = NULL;
	L->id = _used++;
	push_top(L);
	return true;
}

BOOL CSoundRender_Cache::request(cache_cat& cat, u32 id)
{
	// 1. check if cached version available
	id %= cat.size;
	//.	R_ASSERT		(id<cat.size);
	u32& cptr = cat.table[id];
	if (CAT_FREE != cptr)
	{
		// cache line exists - change it's priority and return
		_stat_hit ++;
		cache_line* L = c_storage + cptr;
		move2top(L);
		return FALSE;
	}

	// 2. a line that was never used, or purge oldest item + move it to top
	_stat_miss ++;
	if (!take_new_line())
		move2top(c_end);
	if (c_begin->loopback)
	{
		*c_begin->loopback = CAT_FREE;
		c_begin->loopback = NULL;
	}

	// 3. associate
	cptr = c_begin->id;
	c_begin->loopback = &cptr;

	// 4. fill with data
	return TRUE;
}

void CSoundRender_Cache::initialize(u32 _total_kb_approx, u32 bytes_per_line, bool on_demand)
{
	// before snd_cache_on_demand: twice the requisted memory (to avoid bad configs)
	if (!on_demand)
		_total_kb_approx *= 2;

	// calc
	_line = bytes_per_line;
	_count = ((_total_kb_approx * 1024) / bytes_per_line + 1);
	_total = _count * _line;
	R_ASSERT(_count<CAT_FREE);
	Msg("* sound : cache: %d kb, %d lines, %d bpl", _total / 1024, _count, _line);

	// alloc structs
	// The data is only address space here. A page of it takes memory when a line in it is filled for the first time
	data = (u8*)VirtualAlloc(NULL, _total, MEM_RESERVE, PAGE_READWRITE);
	R_ASSERT2(data, "Out of address space: sound cache");
	c_storage = xr_alloc<cache_line>(_count);
	_used = 0;
	_committed = 0;
	_all_hits = 0;
	_all_misses = 0;

	if (!on_demand)
	{
		const bool committed = !!VirtualAlloc(data, _total, MEM_COMMIT, PAGE_READWRITE);
		R_ASSERT2(committed, "Out of memory: sound cache");
		ZeroMemory(data, _total);
		_committed = _total;
	}
}

void CSoundRender_Cache::disconnect()
{
	// disconnect from CATs
	for (u32 it = 0; it < _used; it++)
	{
		cache_line* L = c_storage + it;
		if (L->loopback)
		{
			*L->loopback = CAT_FREE;
			L->loopback = NULL;
		}
	}
}

void CSoundRender_Cache::destroy()
{
	if (data)
		log_use();
	disconnect();
	if (data)
		VirtualFree(data, 0, MEM_RELEASE);
	data = NULL;
	xr_free(c_storage);
	c_begin = NULL;
	c_end = NULL;
	_total = 0;
	_line = 0;
	_count = 0;
	_used = 0;
	_committed = 0;
}

void CSoundRender_Cache::log_use() const
{
	Msg("* sound : cache: %d of %d lines used, %d kb, %llu hits and %llu misses so far", _used, _count, _committed / 1024,
	    all_hits(), all_misses());
}

void CSoundRender_Cache::cat_create(cache_cat& cat, u32 bytes)
{
	cat.size = bytes / _line;
	if (bytes % _line) cat.size += 1;
	cat.table = xr_alloc<u32>(cat.size);
	Memory.mem_fill32(cat.table, CAT_FREE, cat.size);
}

void CSoundRender_Cache::cat_destroy(cache_cat& cat)
{
	xr_free(cat.table);
	cat.size = 0;
}
