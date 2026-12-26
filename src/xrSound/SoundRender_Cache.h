#ifndef SoundRender_CacheH
#define SoundRender_CacheH
#pragma once

// --- just thoughts ---
// 1. LRU scheme
// 2. O(1) constant time access
// 3. O(1) constant time LRU-find (deque-like?)
// 4. fixed-count of blocks will allow efficient(cyclic) implementation of deque
// 5. allow FAT-like formatting for sources
// 7. bi-directional cache availability tracking
// 9. "touch" protocol
// 10. in case of cache-hit we have to move line to mark it used -> list

struct cache_line;
struct cache_ptr;

//////////////////////////////////////////////////////////////////////////
struct cache_line // internal, LRU queue
{
	cache_line* prev;
	cache_line* next;
	void* data; // pre-formatted
	u32* loopback; // dual-connectivity
	u32 id; // need this for dual-connectivity
};

//////////////////////////////////////////////////////////////////////////
struct cache_cat // cache allocation table
{
	u32* table; // page-table: the line of each page. 32 bits, 1 GB has more than 65535 lines
	u32 size; // in pages
};

#define CAT_FREE			0xffffffff

//////////////////////////////////////////////////////////////////////////
class CSoundRender_Cache
{
	u8* data; // just memory: address space, real only as far as lines were used
	cache_line* c_storage; // just memory
	cache_line* c_begin; // >>> 
	cache_line* c_end; // <<<
	u32 _total; // bytes total (heap)
	u32 _line; // line size (bytes)
	u32 _count; // number of lines
	u32 _used; // lines that held something so far: [0, _used) of c_storage, only these are in the list
	u32 _committed; // bytes of data that can be used
public:
	u32 _stat_hit;
	u32 _stat_miss;
private:
	u64 _all_hits; // since initialize, without those still in _stat_hit and _stat_miss
	u64 _all_misses;

	void push_top(cache_line* line); // a line that is not in the list
	void move2top(cache_line* line); // move one line to TOP-priority
	void disconnect(); // disconnect from CATs
	bool take_new_line(); // the next line that was never used goes to TOP; false: there is none
public:
	BOOL request(cache_cat& cat, u32 id); // TRUE=need to fill, FALSE=cached info avail

	void* get_dataptr(cache_cat& cat, u32 id)
	{
		id %= cat.size;
		return c_storage[cat.table[id]].data;
	} //.
	u32 get_linesize() { return _line; }
	u32 lines_total() const { return _count; }
	u32 lines_used() const { return _used; }
	u64 all_hits() const { return _all_hits + _stat_hit; }
	u64 all_misses() const { return _all_misses + _stat_miss; }
	void log_use() const;
	bool is_cached(const cache_cat& cat, u32 id) const { return cat.table[id % cat.size] != CAT_FREE; }

	void cat_create(cache_cat& cat, u32 bytes);
	void cat_destroy(cache_cat& cat);

	// on_demand: the size as asked for, and memory only for lines that are used. Otherwise twice the size, all at once
	void initialize(u32 _total_kb_approx, u32 bytes_per_line, bool on_demand);
	void destroy();

	void stats_clear()
	{
		_all_hits += _stat_hit;
		_all_misses += _stat_miss;
		_stat_hit = 0;
		_stat_miss = 0;
	}

	CSoundRender_Cache();
	~CSoundRender_Cache();
};
#endif
