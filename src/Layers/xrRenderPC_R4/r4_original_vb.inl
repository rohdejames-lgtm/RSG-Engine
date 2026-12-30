// Included once from r4_loader.cpp. Level load/unload run with render tasks
// quiescent. Only bind() and end_frame() access the mutable cache during play.
namespace rsg_original_vb
{
namespace
{
constexpr u32 max_buffers = 64;
constexpr u32 max_bytes = 4 * 1024 * 1024;
constexpr u32 idle_frames = 45;

struct Entry
{
	u32 count = 0, stride = 0, users = 0, last_frame = 0, uploads = 0;
	u64 offset = 0;
	ref_declaration format;
	ID3DVertexBuffer* vb = nullptr;
	u32 bytes() const { return count * stride; }
};

struct Cache
{
	xrCriticalSection lock;
	xr_map<u32, Entry> entries;
	CStreamReader* source = nullptr;
	u32 capacity = 0, resident = 0, peak = 0;
	u32 uploads = 0, retires = 0, draws = 0, failures = 0;
};

Cache* cache = nullptr;

bool read_manifest(IReader& input)
{
	if (!input.length() || input.length() > 4096)
		return false;

	while (!input.eof())
	{
		xr_string line;
		input.r_string(line);
		u32 values[3] = {};
		size_t pos = 0;
		for (u32& value : values)
		{
			while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t'))
				++pos;
			const size_t start = pos;
			while (pos < line.size() && line[pos] >= '0' && line[pos] <= '9')
			{
				if (pos - start >= 8)
					return false;
				value = value * 10 + (line[pos++] - '0');
			}
			if (start == pos)
				return false;
		}

		const u32 id = values[0], count = values[1], stride = values[2];
		if (pos != line.size() || !count || !stride || u64(count) * stride > max_bytes ||
			cache->entries.size() >= max_buffers || cache->entries.count(id))
			return false;
		Entry& item = cache->entries[id];
		item.count = count;
		item.stride = stride;
		cache->capacity += item.bytes();
	}
	return !cache->entries.empty();
}

// Only accept Works' four known visual shapes. Hierarchy and LOD children
// must be links, or nested meshes could hide another user of the same VB.
bool check_owners(IReader& records)
{
	u32 id = 0, expected = 0;
	bool valid = true;
	IReader* visual = nullptr;
	while ((visual = records.open_chunk_iterator(id, visual)) != nullptr)
	{
		ogf_header header;
		if (id != expected++ || visual->find_chunk(OGF_HEADER) != sizeof(header))
		{
			valid = false;
			break;
		}
		visual->r(&header, sizeof(header));
		if (header.format_version != xrOGF_FormatVersion)
		{
			valid = false;
			break;
		}
		if (header.type == MT_HIERRARHY || header.type == MT_LOD)
		{
			if (visual->find_chunk(OGF_CHILDREN_L) && !visual->find_chunk(OGF_CHILDREN))
				continue;
			valid = false;
			break;
		}
		if ((header.type != MT_NORMAL && header.type != MT_TREE_ST) ||
			visual->find_chunk(OGF_GCONTAINER) != 6 * sizeof(u32))
		{
			valid = false;
			break;
		}
		const auto it = cache->entries.find(visual->r_u32());
		if (it == cache->entries.end())
			continue;
		const u32 base = visual->r_u32(), count = visual->r_u32();
		if (header.type != MT_NORMAL || !count || u64(base) + count > it->second.count)
		{
			valid = false;
			break;
		}
		++it->second.users;
	}
	if (visual)
		visual->close();
	for (const auto& pair : cache->entries)
		if (!pair.second.users)
			return false;
	return valid;
}

// Validate the entire sidecar before changing a single eager allocation.
// The retained child reader owns the file mapping and only maps a window.
bool check_geometry(CStreamReader& source)
{
	const u32 total = source.r_u32();
	if (cache->entries.rbegin()->first >= total)
		return false;
	for (u32 id = 0; id < total; ++id)
	{
		D3DVERTEXELEMENT9 decl[MAXD3DDECLLENGTH + 1];
		u32 length = 0;
		do
		{
			if (length >= MAXD3DDECLLENGTH + 1 || source.elapsed64() < sizeof(*decl))
				return false;
			source.r(&decl[length], sizeof(*decl));
		} while (decl[length++].Stream != 0xff);
		if (source.elapsed64() < sizeof(u32))
			return false;
		const u32 count = source.r_u32(), stride = D3DXGetDeclVertexSize(decl, 0);
		const u64 bytes = u64(count) * stride;
		if (!stride || bytes > source.elapsed64())
			return false;
		const auto it = cache->entries.find(id);
		if (it != cache->entries.end())
		{
			Entry& item = it->second;
			if (item.count != count || item.stride != stride)
				return false;
			item.offset = source.tell64();
			item.format = dxRenderDeviceRender::Instance().Resources->_CreateDecl(decl);
		}
		if (id == cache->entries.rbegin()->first)
			return true;
		source.advance64(s64(bytes));
	}
	return false;
}

void retire(u32 id, Entry& item, LPCSTR reason)
{
	if (!item.vb)
		return;
	const u32 before = cache->resident;
	_RELEASE(item.vb);
	cache->resident -= item.bytes();
	++cache->retires;
	Msg("[RSG-ORIGINAL] event=retire frame=%u vb=%u bytes=%u before=%u after=%u last_draw=%u reason=%s",
		Device.dwFrame, id, item.bytes(), before, cache->resident, item.last_frame, reason);
}
} // namespace

void prepare(IReader* level, CStreamReader* geometry)
{
	if (!Core.ParamsData.test(ECoreParams::rsg_outlands_junction) ||
		_stricmp(g_pGameLevel->name().c_str(), "wm04_works") != 0)
		return;

	VERIFY(!cache);
	cache = xr_new<Cache>();
	IReader* input = FS.r_open("$app_data_root$", "rsg_original_vb.ltx");
	bool valid = input && read_manifest(*input) && !FS.exist("$level$", "level.geom2");
	if (input)
		FS.r_close(input);
	if (valid)
	{
		IReader* visuals = level->open_chunk(fsL_VISUALS);
		valid = visuals && check_owners(*visuals);
		if (visuals)
			visuals->close();
	}
	if (valid)
	{
		cache->source = geometry->open_chunk(fsL_VB);
		valid = cache->source && check_geometry(*cache->source);
	}
	if (!valid)
	{
		if (cache->source)
			cache->source->close();
		xr_delete(cache);
		Msg("! [RSG-ORIGINAL] event=disabled level=wm04_works reason=manifest_or_preflight fallback=stock");
		return;
	}
	Msg("[RSG-ORIGINAL] event=enabled level=wm04_works buffers=%u capacity=%u idle_frames=%u policy=draw_sync",
		u32(cache->entries.size()), cache->capacity, idle_frames);
}

bool deferred(u32 id)
{
	return cache && cache->entries.count(id) != 0;
}

void skip(CStreamReader& reader, u32 id, u32 count, u32 stride)
{
	const Entry& item = cache->entries.find(id)->second;
	R_ASSERT(item.count == count && item.stride == stride && item.offset == reader.tell64());
	reader.advance64(item.bytes());
	Msg("[RSG-ORIGINAL] event=defer vb=%u bytes=%u users=%u resident=0", id, item.bytes(), item.users);
}

bool bind(CBackend& commands, u32 id, ID3DIndexBuffer* indices)
{
	// Scene and light passes may record in parallel. Publish the exact original
	// VB once, even when the first draw comes from a shadow pass.
	R_ASSERT(cache && indices);
	xrCriticalSectionGuard guard(cache->lock);
	Entry& item = cache->entries.at(id);
	if (!item.vb)
	{
		CTimer timer;
		timer.Start();
		cache->source->seek64(item.offset);
		BYTE* data = xr_alloc_raw<BYTE>(item.bytes());
		cache->source->r(data, item.bytes());
		const HRESULT result = dx10BufferUtils::CreateVertexBuffer(&item.vb, data, item.bytes());
		xr_free(data);
		if (FAILED(result) || !item.vb)
		{
			_RELEASE(item.vb);
			++cache->failures;
			Msg("! [RSG-ORIGINAL] event=upload_failed frame=%u vb=%u hresult=%08x", Device.dwFrame, id, u32(result));
			R_ASSERT2(false, "Cannot upload an original Works vertex buffer");
			return false;
		}
		const u32 before = cache->resident;
		cache->resident += item.bytes();
		cache->peak = _max(cache->peak, cache->resident);
		++cache->uploads;
		++item.uploads;
		Msg("[RSG-ORIGINAL] event=publish frame=%u vb=%u bytes=%u before=%u after=%u generation=%u cold_ms=%.3f",
			Device.dwFrame, id, item.bytes(), before, cache->resident, item.uploads, timer.GetElapsed_sec() * 1000.f);
	}
	item.last_frame = Device.dwFrame;
	++cache->draws;
	commands.set_Format(item.format._get());
	commands.set_Vertices(item.vb, item.stride);
	commands.set_Indices(indices);
	return true;
}

void end_frame()
{
	if (!cache)
		return;
	xrCriticalSectionGuard guard(cache->lock);
	for (auto& pair : cache->entries)
		if (pair.second.vb && Device.dwFrame - pair.second.last_frame >= idle_frames)
			retire(pair.first, pair.second, "idle");
	if (Device.dwFrame % 120 == 0)
		Msg("[RSG-ORIGINAL] event=sample frame=%u resident=%u peak=%u capacity=%u draws=%u uploads=%u retires=%u failures=%u",
			Device.dwFrame, cache->resident, cache->peak, cache->capacity, cache->draws,
			cache->uploads, cache->retires, cache->failures);
}

void unload()
{
	if (!cache)
		return;
	for (auto& pair : cache->entries)
		retire(pair.first, pair.second, "unload");
	Msg("[RSG-ORIGINAL] event=unload resident=%u peak=%u capacity=%u draws=%u uploads=%u retires=%u failures=%u",
		cache->resident, cache->peak, cache->capacity, cache->draws, cache->uploads, cache->retires, cache->failures);
	cache->source->close();
	xr_delete(cache);
}
}
