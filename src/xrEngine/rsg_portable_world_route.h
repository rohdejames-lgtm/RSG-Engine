#pragma once

#include "rsg_portable_lod_route.h"
#include "rsg_portable_world.h"
#include <map>

namespace rsg_streaming::portable_world_route
{
namespace route = portable_lod_route;
namespace fine = portable_terrain;
namespace lod = portable_lod;
using route::same_cell;
using route::Draw;

inline constexpr wchar_t flag[] = L"-rsg_streaming_portable_world_lod_check";

struct Files
{
	std::filesystem::path terrain, proxy;
};

inline int run(const std::array<Files, 3>& files, std::ostream& log)
{
	const auto fail = [&log](const char* reason)
	{
		log << "world_lod_failed " << reason << '\n';
		return 2;
	};

	lod::PagedWorld world;
	// East precedes west in the mount order so the seam check is independent of it.
	for (const auto shard : {2u, 0u, 1u})
	{
		const auto status = world.mount(files[shard].terrain, files[shard].proxy);
		if (status != fine::Status::ok)
		{
			log << "world_lod_mount_failed shard " << shard << " status " << static_cast<int>(status) << '\n';
			return 2;
		}
		const fine::CellId first{128 * (static_cast<int>(shard) + 1), 0};
		const auto* index = world.index_for(first);
		if (!index || index->cell_count != 16384 || index->origin_x != -2250 || index->origin_z != -1510 ||
			!same_cell(index->first, first) || !same_cell(index->last, {first.x + 127, 127}))
			return fail("wrong_shard_coverage");
	}

	const auto opened_fine = world.terrain_reads();
	const auto opened_proxy = world.proxy_reads();
	if (opened_fine.reads != 9 || opened_proxy.reads != 9 || opened_fine.bytes != 144 || opened_proxy.bytes != 144)
		return fail("unexpected_metadata_reads");
	log << "world_lod_metadata shards " << world.shard_count() << " cells " << 3 * 16384 <<
		" wmt_reads " << opened_fine.reads << " wmt_bytes " << opened_fine.bytes <<
		" wml_reads " << opened_proxy.reads << " wml_bytes " << opened_proxy.bytes << '\n';

	constexpr double z = -103.5;
	const auto minimum = world.owner(-202., -1510.);
	if (!minimum || !same_cell(minimum->cell, {128, 0}) || world.owner(-202.125, z) || world.owner(5942., z) ||
		world.owner(1846., -1510.125) || world.owner(1846., 538.))
		return fail("outer_ownership");
	fine::Cell outside_cell{};
	lod::Proxy outside_proxy{};
	outside_cell.id = outside_proxy.id = {256, 87};
	if (world.read_cell({127, 87}, outside_cell) != fine::Status::missing_cell ||
		world.read_proxy({512, 87}, outside_proxy) != fine::Status::missing_cell ||
		!same_cell(outside_cell.id, {256, 87}) || !same_cell(outside_proxy.id, {256, 87}) ||
		world.terrain_reads().reads != opened_fine.reads || world.proxy_reads().reads != opened_proxy.reads)
		return fail("outside_requested_payload");

	struct Seam
	{
		int x, east;
		unsigned hits = 0, upgrades = 0, downgrades = 0;
		Draw prior = Draw::hidden;
	};
	std::array<Seam, 2> seams{{{1846, 256}, {3894, 384}}};
	std::map<std::pair<int, int>, route::Resident> tiles;
	route::Counts counts;
	unsigned samples = 0, peak_tracked = 0;
	const auto sample = [&](double x, double current_z, bool inside)
	{
		const auto owner = world.owner(x, current_z);
		if (bool(owner) != inside)
			return false;
		if (owner)
		{
			constexpr int radius = 3;
			static_assert(radius * fine::cell_side >= route::distances.far_visible);
			for (int ix = owner->cell.x - radius; ix <= owner->cell.x + radius; ++ix)
				for (int iz = owner->cell.z - radius; iz <= owner->cell.z + radius; ++iz)
					if (world.index_for({ix, iz}))
						tiles.try_emplace({ix, iz}).first->second.id = {ix, iz};
		}
		peak_tracked = (std::max)(peak_tracked, static_cast<unsigned>(tiles.size()));
		unsigned full = 0, proxy = 0;
		for (auto tile = tiles.begin(); tile != tiles.end();)
		{
			auto& current = tile->second;
			if (!route::advance(current, x, current_z, *world.index_for(current.id), world, world, counts, log))
				return false;
			full += bool(current.full);
			proxy += bool(current.proxy);
			if (!current.full && !current.proxy && !current.wanted_full && !current.pending_proxy)
				tile = tiles.erase(tile);
			else
				++tile;
		}
		if (owner && samples != 0)
		{
			const auto current = tiles.find({owner->cell.x, owner->cell.z});
			if (current == tiles.end() || !current->second.collision_ready)
				return false;
		}
		for (auto& seam : seams)
		{
			const auto east = tiles.find({seam.east, 87});
			const auto draw = east == tiles.end() ? Draw::hidden : east->second.draw;
			seam.upgrades += seam.prior == Draw::proxy && draw == Draw::full;
			seam.downgrades += seam.prior == Draw::full && draw == Draw::proxy;
			seam.prior = draw;
			if (!inside || x != seam.x)
				continue;

			const auto west = tiles.find({seam.east - 1, 87});
			const auto left = world.owner(x - 0.125, current_z);
			const auto right = world.owner(x + 0.125, current_z);
			if (!left || !right || !same_cell(left->cell, {seam.east - 1, 87}) ||
				!same_cell(owner->cell, {seam.east, 87}) || !same_cell(right->cell, owner->cell) ||
				east == tiles.end() || west == tiles.end() || !east->second.collision_ready || !west->second.collision_ready)
				return false;

			const auto& west_cell = *west->second.full;
			const auto& east_cell = *east->second.full;
			for (int i = 0; i < fine::vertices_per_side; ++i)
			{
				const auto west_y = west_cell.vertices[fine::detail::vertex_index(fine::quads_per_side, i)].y;
				const auto east_y = east_cell.vertices[fine::detail::vertex_index(0, i)].y;
				if (fine::detail::float_bits(west_y) != fine::detail::float_bits(east_y))
					return false;
			}
			const auto west_y = route::height(west_cell, left->index, x, current_z);
			const auto east_y = route::height(east_cell, owner->index, x, current_z);
			if (!(std::abs(west_y - east_y) <= 0.000001))
				return false;
			++seam.hits;
			log << "world_lod_seam x " << x << " z " << current_z << " east_cell " << seam.east
				<< " height " << east_y << " crossing " << seam.hits << '\n';
		}
		counts.peak_full = (std::max)(counts.peak_full, full);
		counts.peak_proxy = (std::max)(counts.peak_proxy, proxy);
		++samples;
		return true;
	};

	constexpr int start_x = 1846 - 48;
	constexpr int end_x = 3894 + 48;
	if (!sample(start_x, z, true))
		return fail("cold_route_sample");
	for (int x = start_x; x <= end_x; x += 4)
	{
		if (!sample(x, z, true))
		{
			log << "world_lod_outbound_x " << x << '\n';
			return fail("outbound_route_sample");
		}
	}
	for (int x = end_x - 4; x >= start_x; x -= 4)
	{
		if (!sample(x, z, true))
		{
			log << "world_lod_return_x " << x << '\n';
			return fail("return_route_sample");
		}
	}
	if (!sample(start_x, -1570., false) || !tiles.empty() || counts.full_reads != counts.full_retires ||
		counts.proxy_reads != counts.proxy_retires || counts.peak_full > 4 || counts.peak_proxy > 30 || peak_tracked > 80)
		return fail("route_retirement_or_residency");
	for (const auto& seam : seams)
	{
		if (seam.hits != 2 || seam.upgrades != 2 || seam.downgrades != 2)
			return fail("seam_revisit_or_draw_continuity");
		log << "world_lod_transition x " << seam.x << " proxy_to_full " << seam.upgrades <<
			" full_to_proxy " << seam.downgrades << '\n';
	}

	const auto used_fine = world.terrain_reads();
	const auto used_proxy = world.proxy_reads();
	const auto fine_bytes = used_fine.bytes - opened_fine.bytes;
	const auto proxy_bytes = used_proxy.bytes - opened_proxy.bytes;
	if (fine_bytes + proxy_bytes >= 16u * 1024u * 1024u)
		return fail("payload_budget");

	log << "world_lod_payload wmt_reads " << used_fine.reads - opened_fine.reads << " wmt_bytes " << fine_bytes <<
		" wml_reads " << used_proxy.reads - opened_proxy.reads << " wml_bytes " << proxy_bytes << '\n';
	log << "world_lod_cpu_route_verified samples " << samples << " full_loads " << counts.full_reads
		<< " full_retires " << counts.full_retires << " proxy_loads " << counts.proxy_reads
		<< " proxy_retires " << counts.proxy_retires << " peak_full " << counts.peak_full
		<< " peak_proxy " << counts.peak_proxy << " peak_tracked " << peak_tracked << '\n';
	return log ? 0 : 2;
}
}
