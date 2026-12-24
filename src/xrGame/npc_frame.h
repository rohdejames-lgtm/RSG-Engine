#pragma once
// A picture of all living objects of one frame as plain data: no pointers into
// the engine, so it may be read on any thread and may outlive every object in it.
// Script workers read the rows through LuaJIT's FFI, hence the fixed layout and
// the C type names. No engine headers: tests/npc_frame builds this file alone.
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <vector>

// The fields are written once and used twice: as the C++ struct and as the text
// a worker state gives to ffi.cdef. Both therefore always agree.
#define NPC_FRAME_TEXT_(...) #__VA_ARGS__
#define NPC_FRAME_TEXT(...) NPC_FRAME_TEXT_(__VA_ARGS__)

#define NPC_ROW_FIELDS \
	uint32_t id; /* 65535 is no object, ids go beyond it (xrCore/wide_id.h) */ \
	uint16_t slot; \
	uint16_t script_set; /* bit n: script[n] was published by a script */ \
	uint32_t spawn_serial; /* tells the new owner of a reused id from the old one */ \
	uint8_t kind; /* npc_frame_space::row_kind */ \
	uint8_t flags; /* npc_frame_space::row_flags */ \
	uint8_t team; \
	uint8_t squad; \
	uint8_t group; \
	uint8_t mental; /* stalkers: mental state, body state, movement type */ \
	uint8_t body; \
	uint8_t move; \
	int32_t community; /* index, -1 = none */ \
	int32_t monster_community; \
	int32_t rank; \
	int32_t reputation; \
	uint32_t enemy_id; /* selected enemy, 0xffff = none */ \
	uint32_t level_vertex; \
	float pos[3]; \
	float center[3]; \
	float eye_pos[3]; \
	float eye_dir[3]; \
	float health; \
	float view_range; \
	float view_fov; \
	float script[16]; /* facts published by scripts of the game's state */

#define NPC_PAIR_FIELDS \
	uint16_t observer_slot; \
	uint16_t target_slot; \
	uint8_t flags; /* npc_frame_space::pair_flags */ \
	int8_t relation; /* the observer's relation to the target as the script function relation() gives it */ \
	uint16_t reserved; \
	float dist; \
	uint32_t memory_time; /* enemy pairs: level time the observer last noticed the target, ms */

#define NPC_HEAD_FIELDS \
	uint32_t frame; \
	uint32_t time_ms; /* level time the facts were read at */ \
	uint32_t script_generation; /* raised when the scripts are loaded again */ \
	uint32_t relation_counter; /* value of the relation change counter the pairs were tested at */ \
	uint32_t row_count; \
	uint32_t reserved; \
	float script[16]; /* facts about the whole frame published by scripts (weather, time, settings) */

struct npc_row
{
	NPC_ROW_FIELDS
};

struct pair_row
{
	NPC_PAIR_FIELDS
};

struct npc_frame_head
{
	NPC_HEAD_FIELDS
};

static_assert(sizeof(npc_row) == 168, "npc_row has padding: scripts would read wrong fields");
static_assert(sizeof(pair_row) == 16, "pair_row has padding");
static_assert(sizeof(npc_frame_head) == 88, "npc_frame_head has padding");

namespace npc_frame_space
{
	enum row_kind { kind_other = 0, kind_actor = 1, kind_stalker = 2, kind_monster = 3 };

	enum row_flags
	{
		row_alive = 1,
		row_visible_for_ai = 2,
		row_human = 4,
		row_wounded = 8,
		row_has_enemy = 16,
		row_thinks = 32 // has memory of its own: may be an observer
	};

	enum pair_flags
	{
		pair_relation_enemy = 1, // is_relation_enemy(observer, target)
		pair_tests_passed = 2 // the engine's tests in front of the enemy script would let this pair through
	};

	enum pair_list { list_enemy = 0, list_vision = 1, list_fire = 2, list_count = 3 };

	const uint16_t no_slot = 0xffff;

	// What a worker state passes to ffi.cdef
	inline const char* ffi_text()
	{
		return "typedef struct npc_row {" NPC_FRAME_TEXT(NPC_ROW_FIELDS) "} npc_row;\n"
			"typedef struct pair_row {" NPC_FRAME_TEXT(NPC_PAIR_FIELDS) "} pair_row;\n"
			"typedef struct npc_frame_head {" NPC_FRAME_TEXT(NPC_HEAD_FIELDS) "} npc_frame_head;\n";
	}
}

struct npc_frame
{
	npc_frame_head head; // first: a pointer to the frame is a pointer to its head
	std::vector<npc_row> rows; // dense, slot = index
	std::vector<pair_row> pairs[npc_frame_space::list_count]; // sorted by observer, then target
	std::vector<uint32_t> first_pair[npc_frame_space::list_count]; // per slot: start of its range; one more entry at the end
	std::vector<uint16_t> slot_of_id; // 65536 entries, more once there is a higher id; no_slot = not present

	npc_frame()
	{
		memset(&head, 0, sizeof(head));
	}

	// Empty again, with the memory kept
	void restart()
	{
		if (slot_of_id.empty())
			slot_of_id.assign(65536, npc_frame_space::no_slot);
		for (const npc_row& row : rows)
			slot_of_id[row.id] = npc_frame_space::no_slot;
		rows.clear();
		for (int list = 0; list < npc_frame_space::list_count; ++list)
		{
			pairs[list].clear();
			first_pair[list].clear();
		}
		memset(&head, 0, sizeof(head));
	}

	void set_slot(size_t row)
	{
		const uint32_t id = rows[row].id;
		if (id >= slot_of_id.size())
			slot_of_id.resize(size_t(id) + 4096, npc_frame_space::no_slot);
		rows[row].slot = uint16_t(row);
		slot_of_id[id] = uint16_t(row);
	}

	uint16_t find_slot(uint32_t id) const
	{
		return id < slot_of_id.size() ? slot_of_id[id] : npc_frame_space::no_slot;
	}

	// After restart() and the rows: gives out the slots. The caller then adds pairs in the
	// order of their slots, and the entries of first_pair with them.
	void index_rows()
	{
		for (size_t i = 0; i < rows.size(); ++i)
			set_slot(i);
		head.row_count = uint32_t(rows.size());
	}

	// The slow way: rows and pairs in any order, then this once
	void finish()
	{
		using namespace npc_frame_space;
		slot_of_id.assign(65536, no_slot);
		for (size_t i = 0; i < rows.size(); ++i)
			set_slot(i);
		head.row_count = uint32_t(rows.size());

		for (int list = 0; list < list_count; ++list)
		{
			std::vector<pair_row>& p = pairs[list];
			std::sort(p.begin(), p.end(), [](const pair_row& a, const pair_row& b)
			{
				return (a.observer_slot != b.observer_slot)
					? (a.observer_slot < b.observer_slot)
					: (a.target_slot < b.target_slot);
			});

			std::vector<uint32_t>& first = first_pair[list];
			first.assign(rows.size() + 1, 0);
			for (const pair_row& pair : p)
				++first[size_t(pair.observer_slot) + 1];
			for (size_t i = 1; i < first.size(); ++i)
				first[i] += first[i - 1];
		}
	}

	const npc_row* row_of_id(uint32_t id) const
	{
		const uint16_t slot = find_slot(id);
		return (slot == npc_frame_space::no_slot) ? nullptr : &rows[slot];
	}

	// The pair of two objects that are both the ones this frame saw under these ids
	const pair_row* find_pair(int list, uint32_t observer_id, uint32_t observer_serial,
	                          uint32_t target_id, uint32_t target_serial) const
	{
		const npc_row* observer = row_of_id(observer_id);
		const npc_row* target = row_of_id(target_id);
		if (!observer || !target)
			return nullptr;
		if (observer->spawn_serial != observer_serial || target->spawn_serial != target_serial)
			return nullptr;

		const std::vector<pair_row>& p = pairs[list];
		const pair_row* begin = p.data() + first_pair[list][observer->slot];
		const pair_row* end = p.data() + first_pair[list][size_t(observer->slot) + 1];
		const uint16_t target_slot = target->slot;
		const pair_row* found = std::lower_bound(begin, end, target_slot, [](const pair_row& pair, uint16_t slot)
		{
			return pair.target_slot < slot;
		});
		return (found != end && found->target_slot == target_slot) ? found : nullptr;
	}
};

namespace npc_frame_space
{
	// Raised by everything that can change the relation of one character to
	// another. A relation stored in a frame is that of now only while this is
	// still the value the frame was built at.
	inline std::atomic<uint32_t>& relation_changes()
	{
		static std::atomic<uint32_t> counter(1);
		return counter;
	}

	inline void relation_changed()
	{
		relation_changes().fetch_add(1, std::memory_order_relaxed);
	}

	// "Is the target an enemy by relation", as tested when the frame was built:
	// 1 yes, 0 no, -1 the frame cannot tell (no frame, a relation changed since,
	// pair not in it, or one of the ids has a new owner)
	inline int stored_relation_enemy(const npc_frame* frame, uint32_t changes_now, uint32_t observer_id,
	                                 uint32_t observer_serial, uint32_t target_id, uint32_t target_serial)
	{
		if (!frame || frame->head.relation_counter != changes_now)
			return -1;
		const pair_row* pair = frame->find_pair(list_enemy, observer_id, observer_serial, target_id, target_serial);
		if (!pair)
			return -1;
		return (pair->flags & pair_relation_enemy) ? 1 : 0;
	}
}

// Where the newest frame is kept. The builder publishes, readers take a
// reference and keep it for as long as they work with it.
class npc_frame_holder
{
public:
	void publish(std::shared_ptr<const npc_frame> frame)
	{
		std::lock_guard<std::mutex> guard(m_lock);
		// The old frame leaves in "frame" and is released after the lock
		m_frame.swap(frame);
	}

	std::shared_ptr<const npc_frame> get() const
	{
		std::lock_guard<std::mutex> guard(m_lock);
		return m_frame;
	}

	void drop()
	{
		publish(std::shared_ptr<const npc_frame>());
	}

private:
	mutable std::mutex m_lock;
	std::shared_ptr<const npc_frame> m_frame;
};
