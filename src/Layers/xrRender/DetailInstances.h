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

// Valid from PrepareVisibility until the next frame's PrepareVisibility.
struct DetailSlotRef
{
	const DetailInstance* items;
	u32 count;
	float distance;
	Fvector min, max;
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
