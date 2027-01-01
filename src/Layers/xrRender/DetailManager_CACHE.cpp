#include "stdafx.h"
#include "DetailManager.h"
#include "../../xrCDB/world_pager.h"

void CDetailManager::cache_Initialize()
{
	// Centroid
	cache_cx = 0;
	cache_cz = 0;

	// Initialize cache-grid
	Slot* slt = cache_pool;
	for (u32 i = 0; i < dm_cache_line; i++)
		for (u32 j = 0; j < dm_cache_line; j++, slt++)
		{
			cache[i][j] = slt;
			cache_Task(j, i, slt);
		}
	VERIFY(cache_Validate());

	for (u32 _mz1 = 0; _mz1 < dm_cache1_line; _mz1++)
	{
		for (u32 _mx1 = 0; _mx1 < dm_cache1_line; _mx1++)
		{
			CacheSlot1& MS = cache_level1[_mz1][_mx1];
			for (int _z = 0; _z < dm_cache1_count; _z++)
				for (int _x = 0; _x < dm_cache1_count; _x++)
					MS.slots[_z * dm_cache1_count + _x] = &cache[_mz1 * dm_cache1_count + _z][_mx1 * dm_cache1_count +
						_x];
		}
	}
}

CDetailManager::Slot* CDetailManager::cache_Query(int r_x, int r_z)
{
	int gx = w2cg_X(r_x + cache_cx);
	VERIFY(gx>=0 && gx<dm_cache_line);
	int gz = w2cg_Z(r_z + cache_cz);
	VERIFY(gz>=0 && gz<dm_cache_line);
	return cache[gz][gx];
}

void CDetailManager::cache_Task(int gx, int gz, Slot* D)
{
	int sx = cg2w_X(gx);
	int sz = cg2w_Z(gz);
	DetailSlot& DS = QueryDB(sx, sz);

	D->empty = (DS.id0 == DetailSlot::ID_Empty) &&
		(DS.id1 == DetailSlot::ID_Empty) &&
		(DS.id2 == DetailSlot::ID_Empty) &&
		(DS.id3 == DetailSlot::ID_Empty);

	// Unpacking
	u32 old_type = D->type;
	D->type = stPending;
	D->sx = sx;
	D->sz = sz;

	D->vis.box.min.set(sx * dm_slot_size, DS.r_ybase(), sz * dm_slot_size);
	D->vis.box.max.set(D->vis.box.min.x + dm_slot_size, DS.r_ybase() + DS.r_yheight(), D->vis.box.min.z + dm_slot_size);
	if (m_world)
		world_slot(sx, sz, D->vis.box.min.y, D->vis.box.max.y);
	D->vis.box.grow(EPS_L);

	for (u32 i = 0; i < dm_obj_in_slot; i++)
	{
		D->G[i].id = DS.r_id(i);
		for (u32 clr = 0; clr < D->G[i].items.size(); clr++)
			poolSI.destroy(D->G[i].items[clr]);
		D->G[i].items.clear();
#ifdef USE_DX11
		// The slot moves to another place: its old blades must not be drawn again.
		for (DetailSlotInstances& packed : D->G[i].packed)
			packed.items.clear_not_free();
		if (D->G[i].old)
			D->G[i].old->clear();
#endif
	}

	if (old_type != stPending)
	{
		VERIFY(stPending == D->type);
		cache_task.push_back(D);
	}
}


BOOL CDetailManager::cache_Validate()
{
	for (u32 z = 0; z < dm_cache_line; z++)
	{
		for (u32 x = 0; x < dm_cache_line; x++)
		{
			int w_x = cg2w_X(x);
			int w_z = cg2w_Z(z);
			Slot* D = cache[z][x];

			if (D->sx != w_x) return FALSE;
			if (D->sz != w_z) return FALSE;
		}
	}
	return TRUE;
}

void CDetailManager::cache_Update(int v_x, int v_z, Fvector& view, int limit)
{
	bool bNeedMegaUpdate = (cache_cx != v_x) || (cache_cz != v_z);
	if (m_world)
	{
		bNeedMegaUpdate |= world_refresh(v_x, v_z);
		if (cache_task.size() > 512) // pages came: fill them in seconds, not in half a minute
			limit = _max(limit, 32);
	}
	// *****	Cache shift
	while (cache_cx != v_x)
	{
		if (v_x > cache_cx)
		{
			// shift matrix to left
			cache_cx ++;
			for (u32 z = 0; z < dm_cache_line; z++)
			{
				Slot* S = cache[z][0];
				for (u32 x = 1; x < dm_cache_line; x++) cache[z][x - 1] = cache[z][x];
				cache[z][dm_cache_line - 1] = S;
				cache_Task(dm_cache_line - 1, z, S);
			}
			// R_ASSERT	(cache_Validate());
		}
		else
		{
			// shift matrix to right
			cache_cx --;
			for (u32 z = 0; z < dm_cache_line; z++)
			{
				Slot* S = cache[z][dm_cache_line - 1];
				for (u32 x = dm_cache_line - 1; x > 0; x--) cache[z][x] = cache[z][x - 1];
				cache[z][0] = S;
				cache_Task(0, z, S);
			}
			// R_ASSERT	(cache_Validate());
		}
	}
	while (cache_cz != v_z)
	{
		if (v_z > cache_cz)
		{
			// shift matrix down a bit
			cache_cz ++;
			for (u32 x = 0; x < dm_cache_line; x++)
			{
				Slot* S = cache[dm_cache_line - 1][x];
				for (u32 z = dm_cache_line - 1; z > 0; z--) cache[z][x] = cache[z - 1][x];
				cache[0][x] = S;
				cache_Task(x, 0, S);
			}
			// R_ASSERT	(cache_Validate());
		}
		else
		{
			// shift matrix up
			cache_cz --;
			for (u32 x = 0; x < dm_cache_line; x++)
			{
				Slot* S = cache[0][x];
				for (u32 z = 1; z < dm_cache_line; z++) cache[z - 1][x] = cache[z][x];
				cache[dm_cache_line - 1][x] = S;
				cache_Task(x, dm_cache_line - 1, S);
			}
			// R_ASSERT	(cache_Validate());
		}
	}

	// Task performer
	if(ps_r2_ls_flags.test(R2FLAG_FAST_DETAILS_UPDATE))
	{
		for (u32 iteration=0; iteration<cache_task.size(); iteration++)
		{
			// Decompress and remove task
			cache_Decompress	(cache_task[iteration]);
			cache_task.erase	(iteration);
		}
	}
	else
	{
		BOOL bFullUnpack = FALSE;
		if (cache_task.size() == dm_cache_size)
		{
			limit = dm_cache_size;
			bFullUnpack = TRUE;
		}

		for (int iteration = 0; cache_task.size() && (iteration < limit); iteration++)
		{
			u32 best_id = 0;
			float best_dist = flt_max;

			if (bFullUnpack)
			{
				best_id = cache_task.size() - 1;
			}
			else
			{
				for (u32 entry = 0; entry < cache_task.size(); entry++)
				{
					// Gain access to data
					Slot* S = cache_task[entry];
					VERIFY(stPending == S->type);

					// Estimate
					Fvector C;
					S->vis.box.getcenter(C);
					float D = view.distance_to_sqr(C);

					// Select
					if (D < best_dist)
					{
						best_dist = D;
						best_id = entry;
					}
				}
			}

			// Decompress and remove task
			cache_Decompress(cache_task[best_id]);
			cache_task.erase(best_id);
		}
	}

	if (bNeedMegaUpdate)
	{
		for (u32 _mz1 = 0; _mz1 < dm_cache1_line; _mz1++)
		{
			for (u32 _mx1 = 0; _mx1 < dm_cache1_line; _mx1++)
			{
				CacheSlot1& MS = cache_level1[_mz1][_mx1];
				MS.empty = TRUE;
				MS.vis.clear();
				for (int _i = 0; _i < dm_cache1_count * dm_cache1_count; _i++)
				{
					Slot* PS = *MS.slots[_i];
					Slot& S = *PS;
					MS.vis.box.merge(S.vis.box);
					if (!S.empty) MS.empty = FALSE;
				}
				MS.vis.box.getsphere(MS.vis.sphere.P, MS.vis.sphere.R);
			}
		}
	}
	if (m_world)
		world_report();
}

DetailSlot& CDetailManager::QueryDB(int sx, int sz)
{
	if (m_world)
	{
		float low, high;
		return world_slot(sx, sz, low, high);
	}
	int db_x = sx + dtH.offs_x;
	int db_z = sz + dtH.offs_z;
	if ((db_x >= 0) && (db_x < int(dtH.size_x)) && (db_z >= 0) && (db_z < int(dtH.size_z)))
	{
		u32 linear_id = db_z * dtH.size_x + db_x;
		return dtSlots[linear_id];
	}
	else
	{
		// Empty slot
		DS_empty.w_id(0, DetailSlot::ID_Empty);
		DS_empty.w_id(1, DetailSlot::ID_Empty);
		DS_empty.w_id(2, DetailSlot::ID_Empty);
		DS_empty.w_id(3, DetailSlot::ID_Empty);
		return DS_empty;
	}
}

//--------------------------------------------------- Paged world (docs/WORLD_FORMAT.md, section 5)

static_assert(float(CDB::WorldGrass::step) == DETAIL_SLOT_SIZE);

static int floor_div(int a, int b) { return a >= 0 ? a / b : -((b - 1 - a) / b); }

// Keeps the middle of level.details, at most 256 x 256 slots
void CDetailManager::world_pattern(IReader& slots)
{
	const u32 file_x = dtH.size_x, file_z = dtH.size_z;
	const bool wide = dtH.version == DETAIL_VERSION_4;
	const u64 stride = wide ? sizeof(DetailSlot) : sizeof(DetailSlot_v3);
	R_ASSERT(file_x && file_z && u64(slots.length()) >= u64(file_x) * file_z * stride);
	dtH.size_x = _min(file_x, 256u);
	dtH.size_z = _min(file_z, 256u);
	dtH.offs_x = dtH.offs_z = 0;
	dtSlots = xr_alloc<DetailSlot>(dtH.size_x * dtH.size_z);
	const u8* from = static_cast<const u8*>(slots.pointer());
	u32 filled = 0;
	for (u32 z = 0; z < dtH.size_z; ++z)
		for (u32 x = 0; x < dtH.size_x; ++x)
		{
			DetailSlot& to = dtSlots[z * dtH.size_x + x];
			const u8* at = from + (u64(z + (file_z - dtH.size_z) / 2) * file_x + x + (file_x - dtH.size_x) / 2) * stride;
			if (wide)
				CopyMemory(&to, at, sizeof(to));
			else
				expand_v3(to, *reinterpret_cast<const DetailSlot_v3*>(at));
			bool any = false;
			for (u32 i = 0; i < dm_obj_in_slot; ++i)
			{
				if (to.r_id(i) >= objects.size())
					to.w_id(i, DetailSlot::ID_Empty);
				any |= to.r_id(i) != DetailSlot::ID_Empty;
			}
			filled += any;
		}
	Msg("[RSG-WORLD] event=grass result=PASS models=%u pattern=%ux%u of=%ux%u filled=%u%% pattern_kb=%u", u32(objects.size()),
		dtH.size_x, dtH.size_z, file_x, file_z, filled * 100 / (dtH.size_x * dtH.size_z),
		u32(dtH.size_x * dtH.size_z * sizeof(DetailSlot) / 1024));
}

// The slot as level.details would have it, good until the next call. low, high: the ground there, level metres
DetailSlot& CDetailManager::world_slot(int sx, int sz, float& low, float& high)
{
	constexpr int step = CDB::WorldGrass::step;
	low = high = m_detail_camera_position.y;
	for (u32 i = 0; i < dm_obj_in_slot; ++i)
		DS_empty.w_id(i, DetailSlot::ID_Empty);
	if (m_world_pages.empty())
		return DS_empty;
	// The page under the middle of the slot
	const auto& first = *m_world_pages.front();
	const int size = int(first.side) * step, x = sx * step + step / 2, z = sz * step + step / 2;
	const std::pair<int, int> key(first.x + floor_div(x - first.x, size) * size, first.z + floor_div(z - first.z, size) * size);
	const auto it = std::lower_bound(m_world_pages.begin(), m_world_pages.end(), key,
		[](const auto& page, const std::pair<int, int>& k) { return std::pair<int, int>(page->x, page->z) < k; });
	if (it == m_world_pages.end() || (*it)->x != key.first || (*it)->z != key.second)
		return DS_empty;
	const auto& page = **it;
	const auto& ground = page.slots[u32(z - page.z) / step * page.side + u32(x - page.x) / step];
	// Blades stand up to 0.6 of their distance outside the slot, where a slope is higher or lower
	low = page.base + float(ground.low) * CDB::WorldGrass::unit - .5f;
	high = page.base + float(ground.high) * CDB::WorldGrass::unit + .5f;
	if (!ground.grows)
		return DS_empty;
	const int nx = int(dtH.size_x), nz = int(dtH.size_z);
	DS_world = dtSlots[(sz - floor_div(sz, nz) * nz) * nx + sx - floor_div(sx, nx) * nx];
	for (DetailPalette& p : DS_world.palette)
	{
		if (!(ground.grows & 1)) p.a0 = 0;
		if (!(ground.grows & 2)) p.a1 = 0;
		if (!(ground.grows & 4)) p.a2 = 0;
		if (!(ground.grows & 8)) p.a3 = 0;
	}
	return DS_world;
}

// Slots of pages that came or left are made anew. After a jump all are, at once and not row by row.
// True: something was
bool CDetailManager::world_refresh(int v_x, int v_z)
{
	m_world_old.clear();
	const bool news = g_pGameLevel->ObjectSpace.GetStaticModel()->world_grass(m_world_seen, m_world_old);
	if (news)
		m_world_pages.swap(m_world_old);
	const int line = int(dm_cache_line);
	const auto renew = [&](int x0, int x1, int z0, int z1)
	{
		for (int z = _max(z0, 0); z <= _min(z1, line - 1); ++z)
			for (int x = _max(x0, 0); x <= _min(x1, line - 1); ++x)
				cache_Task(x, z, cache[z][x]);
	};
	if (_abs(v_x - cache_cx) >= line || _abs(v_z - cache_cz) >= line)
	{
		cache_cx = v_x;
		cache_cz = v_z;
		renew(0, line - 1, 0, line - 1);
		m_world_old.clear();
		return true;
	}
	if (!news)
		return false;
	const auto changed = [&](const auto& pages, const auto& others)
	{
		for (const auto& page : pages)
		{
			if (std::find(others.begin(), others.end(), page) != others.end())
				continue;
			const int sx = floor_div(page->x, CDB::WorldGrass::step), sz = floor_div(page->z, CDB::WorldGrass::step);
			const int last = int(page->side) - 1;
			renew(w2cg_X(sx), w2cg_X(sx + last), w2cg_Z(sz + last), w2cg_Z(sz));
		}
	};
	changed(m_world_old, m_world_pages); // left
	changed(m_world_pages, m_world_old); // came
	m_world_old.clear();
	return true;
}

// The memory of the slots: when it has grown by a quarter, and once when the first grass stands
void CDetailManager::world_report()
{
	if (m_world_pages.empty() || !cache_task.empty())
		return;
	const u64 slots = u64(m_world_pages.size()) * m_world_pages.front()->slots.size();
	const u32 kb = u32((slots * sizeof(CDB::WorldGrass::Slot) + dtH.size_x * dtH.size_z * sizeof(DetailSlot)) / 1024);
	const bool grown = kb > m_world_kb + m_world_kb / 4;
	if (!grown && (m_world_drawn || RDEVICE.dwFrame % 64))
		return;
	u32 with_grass = 0;
	for (u32 i = 0; i < dm_cache_size; ++i)
		for (const SlotPart& part : cache_pool[i].G)
			if (!part.items.empty())
			{
				++with_grass;
				break;
			}
	if (!grown && !with_grass)
		return;
	m_world_kb = _max(m_world_kb, kb);
	m_world_drawn |= with_grass != 0;
	Fvector size;
	g_pGameLevel->ObjectSpace.GetBoundingVolume().getsize(size);
	Msg("[RSG-WORLD] event=grass_memory pages=%u slots=%u slot_kb=%u whole_world_mb=%u near_slots=%u with_grass=%u",
		u32(m_world_pages.size()), u32(slots), kb, u32(double(size.x) * size.z / 4 * sizeof(DetailSlot) / (1 << 20)),
		dm_cache_size, with_grass);
}
