#pragma once

// Grass instances of one frame, prepared once and shared by every pass (DX11).
//
// A detail slot packs its visible blades when its visibility is refreshed (every
// 15-30 frames). A frame only lists those packed slots; no blade is touched again
// until the shared GPU buffer is filled with one copy per slot. Plain data and
// arithmetic only, so tests/grass can build this file without the renderer.

// Matches the structured buffer element of the detail vertex shaders (slot t0).
struct DetailInstance
{
	Fvector hpb;
	float scale;
	Fvector pos;
	float hemi;
	Fvector4 exdata; // terrain normal, opaque alpha
};
static_assert(sizeof(DetailInstance) == 48, "DX11 detail instances must match the shader structured-buffer stride");

// One model with one animation variant in one slot.
struct DetailSlotInstances
{
	xr_vector<DetailInstance> items;
	float distance = 0.f; // squared camera distance at the last refresh, used by the sun shadow fade
	Fvector min, max;     // bounds of the blade positions

	void reset(float distance_sqr)
	{
		items.clear_not_free();
		distance = distance_sqr;
		min.set(flt_max, flt_max, flt_max);
		max.set(-flt_max, -flt_max, -flt_max);
	}

	void add(const DetailInstance& item)
	{
		items.push_back(item);
		min.min(item.pos);
		max.max(item.pos);
	}
};

// --- shaders made before 17 December 2026 -----------------------------------------
// Mods bring grass shaders that know no structured buffer. They take the vertex as
// int4 misc (u, v, height, 4 * blade) and read each blade from the constants
// float4 array[61*4] (three matrix rows, then sun and hemi) and float4 exdata[61]
// (terrain normal, alpha). CDetail finds out which of the two a shader wants.
constexpr u32 DetailOldBatch = 61;

struct DetailOldVertex
{
	float x, y, z;
	s16 u, v, t, mid;
};
static_assert(sizeof(DetailOldVertex) == 20, "Must match the declaration in DetailModel.cpp");

IC s16 detail_old_quant(float v)
{
	const int t = iFloor(v * 16384.f);
	return s16(_max(-32768, _min(32767, t)));
}

IC DetailOldVertex detail_old_vertex(const Fvector& p, float u, float v, float height, u32 blade)
{
	return {p.x, p.y, p.z, detail_old_quant(u), detail_old_quant(v), detail_old_quant(p.y / height), s16(blade * 4)};
}

struct DetailOldInstance
{
	Fvector4 row[4];
};
static_assert(sizeof(DetailOldInstance) == 64, "Old detail shaders read four constants per blade");

// A blade as unpacked; the visible ones are scaled and copied when the slot is refreshed.
struct DetailOldBlade
{
	Fvector i, j, k, pos; // unscaled matrix
	float sun, hemi;
	Fvector normal;
	float alpha; // goes to 1 within a second of being visible
};

struct DetailOldPacked
{
	xr_vector<DetailOldInstance> items;
	xr_vector<Fvector4> exdata;
	xr_vector<u32> blades; // where each item comes from
	bool fading = false;   // some alpha is below 1

	void clear()
	{
		items.clear_not_free();
		exdata.clear_not_free();
		blades.clear_not_free();
		fading = false;
	}
};

// One model in one slot; exists only if one of the model's shaders is an old one.
struct DetailOldPart
{
	xr_vector<DetailOldBlade> blades; // same order as SlotPart::items
	DetailOldPacked packed[3];
	Fvector center;       // of the slot: old shaders were fed one light distance per slot
	float distance = 0.f; // as DetailSlotInstances::distance

	void clear()
	{
		blades.clear_not_free();
		for (DetailOldPacked& p : packed)
			p.clear();
	}

	void reset(const Fvector& slot_center, float distance_sqr)
	{
		center = slot_center;
		distance = distance_sqr;
		for (DetailOldPacked& p : packed)
			p.clear();
	}

	void add(u32 variant, u32 blade, float scale)
	{
		const DetailOldBlade& b = blades[blade];
		DetailOldPacked& p = packed[variant];
		p.items.push_back({{
			{b.i.x * scale, b.j.x * scale, b.k.x * scale, b.pos.x},
			{b.i.y * scale, b.j.y * scale, b.k.y * scale, b.pos.y},
			{b.i.z * scale, b.j.z * scale, b.k.z * scale, b.pos.z},
			{b.sun, b.sun, b.sun, b.hemi}}});
		p.exdata.push_back({b.normal.x, b.normal.y, b.normal.z, b.alpha});
		p.blades.push_back(blade);
		if (b.alpha < 1.f)
			p.fading = true;
	}

	// Once per frame in which the slot is visible.
	void fade(u32 variant, float step)
	{
		DetailOldPacked& p = packed[variant];
		if (!p.fading)
			return;
		p.fading = false;
		for (u32 n = 0; n < p.blades.size(); ++n)
		{
			float& alpha = blades[p.blades[n]].alpha;
			alpha = _min(1.f, alpha + step);
			p.exdata[n].w = alpha;
			if (alpha < 1.f)
				p.fading = true;
		}
	}
};

// Valid from PrepareVisibility until the next frame's PrepareVisibility.
struct DetailSlotRef
{
	const DetailInstance* items;
	u32 count;
	float distance;
	Fvector min, max;
	DetailOldPart* old = nullptr; // set instead of items, min and max for old shaders
};
using DetailSlotRefs = xr_vector<DetailSlotRef>;

struct DetailModelRange
{
	u32 model;
	u32 count; // blades in all slots
	const DetailSlotRefs* slots;

	// Elements of the shared buffer. The main view draws [first, first + count).
	// Sun shadows draw [first, first + sun_count) and the shrunk copies in
	// [sun_faded_first, sun_faded_first + sun_faded_count).
	u32 first, sun_count, sun_faded_first, sun_faded_count;

	bool old_format = false; // drawn from constants, not in the shared buffer
};

// SV_InstanceID ignores StartInstanceLocation, so every range starts at a view of
// its own. Views exist for every DetailViewStep-th element.
constexpr u32 DetailViewStep = 64;
constexpr u32 detail_align(u32 element) { return (element + DetailViewStep - 1) & ~(DetailViewStep - 1); }

IC float detail_sun_scale(float distance, float fade_distance)
{
	float scale = 1.f;
	if (distance > fade_distance)
		scale -= (distance - fade_distance) * 0.005f;
	return scale;
}

IC float detail_light_scale(const Fvector& pos, const Fvector& light, float range_sqr)
{
	if (light.distance_to_sqr(pos) >= range_sqr)
		return 0.f;
	return 1.f - pos.distance_to_xz_sqr(light) * 0.005f;
}

// True only if detail_light_scale() is <= 0 for every blade of the slot. The
// margin covers rounding, so blades at the edge still take the exact test.
IC bool detail_slot_unlit(const DetailSlotRef& slot, const Fvector& light, float range_sqr)
{
	const float dx = _max(0.f, _max(slot.min.x - light.x, light.x - slot.max.x));
	const float dy = _max(0.f, _max(slot.min.y - light.y, light.y - slot.max.y));
	const float dz = _max(0.f, _max(slot.min.z - light.z, light.z - slot.max.z));
	const float xz_sqr = dx * dx + dz * dz;
	return xz_sqr > 200.f * 1.001f || xz_sqr + dy * dy > range_sqr * 1.001f;
}

// Old shaders: one factor for all blades of a slot, as the engine had it for them.
IC float detail_old_light_scale(const DetailOldPart& part, const Fvector& light, float range_sqr)
{
	return detail_light_scale(part.center, light, range_sqr);
}

// Copies blades into the constants of one draw. `exdata` is null if the shader has none.
IC void detail_old_copy(const DetailOldPacked& from, u32 first, u32 count, float scale,
	DetailOldInstance* array, Fvector4* exdata)
{
	const DetailOldInstance* items = &from.items[first];
	if (scale == 1.f)
		memcpy(array, items, count * sizeof(DetailOldInstance));
	else
		for (u32 n = 0; n < count; ++n)
		{
			for (u32 r = 0; r < 3; ++r)
			{
				const Fvector4& row = items[n].row[r];
				array[n].row[r] = {row.x * scale, row.y * scale, row.z * scale, row.w};
			}
			array[n].row[3] = items[n].row[3];
		}
	if (exdata)
		memcpy(exdata, &from.exdata[first], count * sizeof(Fvector4));
}

// Cuts the visible blades of a model into draws of at most `batch` blades.
// scale(slot) returns the size factor of a slot, <= 0 leaves it out. begin(array, exdata)
// provides the constants of the next draw, false if there are none; draw(count) submits.
template <typename Scale, typename Begin, typename Draw>
IC void detail_old_draw(const DetailSlotRefs& slots, u32 variant, u32 batch, Scale scale, Begin begin, Draw draw)
{
	DetailOldInstance* array = nullptr;
	Fvector4* exdata = nullptr;
	u32 filled = 0;
	for (const DetailSlotRef& slot : slots)
	{
		const float factor = scale(slot);
		if (factor <= 0.f)
			continue;
		for (u32 done = 0; done < slot.count;)
		{
			if (!filled && !begin(array, exdata))
				return;
			const u32 count = _min(batch - filled, slot.count - done);
			detail_old_copy(slot.old->packed[variant], done, count, factor, array + filled,
				exdata ? exdata + filled : nullptr);
			done += count;
			filled += count;
			if (filled == batch)
			{
				draw(filled);
				filled = 0;
			}
		}
	}
	if (filled)
		draw(filled);
}

// Places the model's blades from element `first` on; returns the end.
IC u32 detail_layout(DetailModelRange& range, u32 first, bool sun, float fade_distance)
{
	range.first = first;
	range.sun_count = range.sun_faded_count = 0;
	if (sun)
	{
		for (const DetailSlotRef& slot : *range.slots)
		{
			if (!(slot.distance > fade_distance))
				range.sun_count += slot.count;
			else if (detail_sun_scale(slot.distance, fade_distance) > 0.f)
				range.sun_faded_count += slot.count;
		}
	}
	range.sun_faded_first = detail_align(first + range.count);
	return range.sun_faded_count ? range.sun_faded_first + range.sun_faded_count : first + range.count;
}

// Writes the elements placed by detail_layout(). `out` may be write-combined
// memory: every element is written once and never read.
IC void detail_fill(DetailInstance* out, const DetailModelRange& range, bool sun, float fade_distance)
{
	DetailInstance* near_out = out + range.first;
	if (!sun)
	{
		for (const DetailSlotRef& slot : *range.slots)
		{
			memcpy(near_out, slot.items, slot.count * sizeof(DetailInstance));
			near_out += slot.count;
		}
		return;
	}

	DetailInstance* far_out = near_out + range.sun_count;
	DetailInstance* faded_out = out + range.sun_faded_first;
	for (const DetailSlotRef& slot : *range.slots)
	{
		if (!(slot.distance > fade_distance))
		{
			memcpy(near_out, slot.items, slot.count * sizeof(DetailInstance));
			near_out += slot.count;
			continue;
		}

		memcpy(far_out, slot.items, slot.count * sizeof(DetailInstance));
		far_out += slot.count;
		const float scale = detail_sun_scale(slot.distance, fade_distance);
		if (scale <= 0.f)
			continue;
		for (u32 i = 0; i < slot.count; ++i)
		{
			DetailInstance item = slot.items[i];
			item.scale *= scale;
			*faded_out++ = item;
		}
	}
}
