#pragma once

#include "rsg_portable_lod_route.h"
#include <map>

namespace rsg_streaming::portable_paged_lod_route
{
namespace route = portable_lod_route;
namespace fine = portable_terrain;
namespace lod = portable_lod;
using route::same_cell;
using route::Draw;

inline constexpr wchar_t flag[] = L"-rsg_streaming_portable_paged_lod_check";

inline int run(const std::filesystem::path& full_path, const std::filesystem::path& proxy_path, std::ostream& log)
{
	const auto fail = [&log](const char* reason)
	{
		log << "paged_lod_failed " << reason << '\n';
		return 2;
	};

	lod::PagedReader reader;
	const auto status = reader.open(full_path, proxy_path);
	if (status != fine::Status::ok)
	{
		log << "paged_lod_open_failed status " << static_cast<int>(status) << '\n';
		return 2;
	}
	const auto& proxy_index = *reader.index();
	const auto& index = proxy_index.coverage();
	if (index.cell_count != 26190 || index.origin_x != -2250 || index.origin_z != -1510 ||
		!same_cell(index.first, {-286, 0}) || !same_cell(index.last, {4, 89}))
		return fail("wrong_corridor_coverage");

	const auto fine_open = reader.terrain_reads();
	const auto proxy_open = reader.proxy_reads();
	if (fine_open.reads != 3 || proxy_open.reads != 3 || fine_open.bytes != 48 || proxy_open.bytes != 48)
		return fail("unexpected_metadata_io");
	log << "paged_lod_open cells " << index.cell_count << " reads " << fine_open.reads + proxy_open.reads
		<< " bytes " << fine_open.bytes + proxy_open.bytes << '\n';

	for (const auto id : {index.first, index.last})
	{
		const bool minimum = same_cell(id, index.first);
		const auto edge = minimum ? 0 : fine::cell_side;
		const auto x = double(fine::detail::cell_origin(index.origin_x, id.x) + edge);
		const auto z = double(fine::detail::cell_origin(index.origin_z, id.z) + edge);
		const auto owner = index.owner(x, z);
		const auto proxy_owner = proxy_index.owner(x, z);
		const auto outside = minimum ? -0.125 : 0.125;
		if (!owner || !proxy_owner || !same_cell(owner->cell, id) || !same_cell(*proxy_owner, id) ||
			index.owner(x + outside, z) || proxy_index.owner(x, z + outside))
			return fail("outer_edge_ownership");
	}

	const fine::CellId focus{-1, 87};
	fine::Cell full{};
	lod::Proxy proxy{};
	full.id = proxy.id = focus;
	if (reader.read_cell({-287, 87}, full) != fine::Status::missing_cell ||
		reader.read_proxy({5, 87}, proxy) != fine::Status::missing_cell ||
		!same_cell(full.id, focus) || !same_cell(proxy.id, focus) ||
		reader.terrain_reads().reads != fine_open.reads || reader.proxy_reads().reads != proxy_open.reads)
		return fail("out_of_coverage_read");
	if (reader.read_proxy(focus, proxy) != fine::Status::ok ||
		reader.terrain_reads().bytes - fine_open.bytes != 2928 ||
		reader.proxy_reads().bytes - proxy_open.bytes != lod::record_bytes)
		return fail("cold_proxy_io");
	if (reader.read_cell(focus, full) != fine::Status::ok || !lod::detail::matches_fine(proxy, full))
		return fail("fine_proxy_samples_differ");

	std::map<std::pair<int, int>, route::Resident> tiles;
	route::Counts counts;
	unsigned samples = 0, seam_crossings = 0, peak_tracked = 0;
	unsigned focus_proxy_to_full = 0, focus_full_to_proxy = 0;
	Draw prior_focus = Draw::hidden;
	std::optional<double> seam_height;
	const auto sample = [&](double x, double z, bool require_owner)
	{
		const auto owner = index.owner(x, z);
		const auto proxy_owner = proxy_index.owner(x, z);
		if (bool(owner) != require_owner || bool(owner) != bool(proxy_owner) ||
			(owner && !same_cell(owner->cell, *proxy_owner)))
			return false;

		// The 36 m far radius needs up to three 16 m cells beyond the owner.
		constexpr int scan_radius = 3;
		static_assert(scan_radius * fine::cell_side >= route::distances.far_visible);
		if (owner)
		{
			for (int ix = owner->cell.x - scan_radius; ix <= owner->cell.x + scan_radius; ++ix)
				for (int iz = owner->cell.z - scan_radius; iz <= owner->cell.z + scan_radius; ++iz)
					if (index.offset({ix, iz}))
						tiles.try_emplace({ix, iz}).first->second.id = {ix, iz};
		}

		peak_tracked = (std::max)(peak_tracked, static_cast<unsigned>(tiles.size()));
		unsigned full_resident = 0, proxy_resident = 0;
		Draw focus_draw = Draw::hidden;
		for (auto tile = tiles.begin(); tile != tiles.end();)
		{
			auto& resident = tile->second;
			if (!route::advance(resident, x, z, index, reader, reader, counts, log))
				return false;
			if (same_cell(resident.id, focus))
				focus_draw = resident.draw;
			full_resident += bool(resident.full);
			proxy_resident += bool(resident.proxy);
			if (!resident.full && !resident.proxy && !resident.wanted_full && !resident.pending_proxy)
				tile = tiles.erase(tile);
			else
				++tile;
		}
		focus_proxy_to_full += prior_focus == Draw::proxy && focus_draw == Draw::full;
		focus_full_to_proxy += prior_focus == Draw::full && focus_draw == Draw::proxy;
		prior_focus = focus_draw;

		if (owner && samples != 0)
		{
			const auto tile = tiles.find({owner->cell.x, owner->cell.z});
			if (tile == tiles.end() || !tile->second.collision_ready)
				return false;
		}
		if (x == index.origin_x)
		{
			if (!owner || owner->cell.x != 0)
				return false;
			const auto west = tiles.find({-1, owner->cell.z});
			const auto east = tiles.find({0, owner->cell.z});
			const auto west_at = index.owner(x - 0.125, z);
			if (west == tiles.end() || east == tiles.end() || !west_at ||
				!west->second.collision_ready || !east->second.collision_ready ||
				!same_cell(west_at->cell, west->second.id))
				return false;
			const auto west_y = route::height(*west->second.full, west_at->index, x, z);
			const auto east_y = route::height(*east->second.full, owner->index, x, z);
			if (!(std::abs(west_y - east_y) <= 0.000001) || (seam_height && *seam_height != east_y))
				return false;
			seam_height = east_y;
			++seam_crossings;
		}

		counts.peak_full = (std::max)(counts.peak_full, full_resident);
		counts.peak_proxy = (std::max)(counts.peak_proxy, proxy_resident);
		++samples;
		return true;
	};

	constexpr double z = -103.5;
	if (!sample(-2284., z, true))
		return fail("cold_route_sample");
	for (int x = -2284; x <= -2238; ++x)
	{
		if (!sample(x, z, true))
		{
			log << "paged_lod_route_x " << x << '\n';
			return fail("outbound_route_sample");
		}
	}
	for (int x = -2239; x >= -2284; --x)
	{
		if (!sample(x, z, true))
		{
			log << "paged_lod_route_x " << x << '\n';
			return fail("return_route_sample");
		}
	}
	if (!sample(-2284., -1570., false) || !tiles.empty() || seam_crossings != 2 ||
		focus_proxy_to_full < 2 || focus_full_to_proxy < 2 ||
		counts.full_reads != counts.full_retires || counts.proxy_reads != counts.proxy_retires ||
		counts.peak_full > 4 || counts.peak_proxy > 30 || peak_tracked > 80)
		return fail("route_retire_or_residency");

	const auto fine_io = reader.terrain_reads();
	const auto proxy_io = reader.proxy_reads();
	const auto fine_bytes = fine_io.bytes - fine_open.bytes;
	const auto proxy_bytes = proxy_io.bytes - proxy_open.bytes;
	if (fine_bytes + proxy_bytes >= 500000)
		return fail("payload_io_budget");
	log << "paged_lod_cpu_route_verified samples " << samples << " seam_crossings " << seam_crossings
		<< " seam_height " << *seam_height << " focus_proxy_to_full " << focus_proxy_to_full
		<< " focus_full_to_proxy " << focus_full_to_proxy << " full_reads " << counts.full_reads
		<< " full_retires " << counts.full_retires << " proxy_reads " << counts.proxy_reads
		<< " proxy_retires " << counts.proxy_retires << " peak_full " << counts.peak_full
		<< " peak_proxy " << counts.peak_proxy << " peak_tracked " << peak_tracked << '\n'
		<< "paged_lod_payload wmt_reads " << fine_io.reads - fine_open.reads << " wmt_bytes " << fine_bytes
		<< " wml_reads " << proxy_io.reads - proxy_open.reads << " wml_bytes " << proxy_bytes << '\n';
	return log ? 0 : 2;
}
}
