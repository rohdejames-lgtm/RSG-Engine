#pragma once

#include "rsg_portable_lod.h"
#include <memory>
#include <vector>

namespace rsg_streaming::portable_lod
{
// Each shard has its own fixed-size on-disk index, with global cell IDs.
// Mounting reads package metadata only. A record is validated on demand.
class PagedWorld
{
	std::vector<std::unique_ptr<PagedReader>> shards_;

	static const fine::PackageIndex& coverage(const PagedReader& shard)
	{
		return shard.index()->coverage();
	}

	PagedReader* shard_for(CellId id) const
	{
		for (const auto& shard : shards_)
			if (coverage(*shard).offset(id))
				return shard.get();
		return nullptr;
	}

	Status check_shared_borders(const PagedReader& shard, const fine::Cell& cell)
	{
		struct Border
		{
			int dx, dz, local_first, remote_first, stride;
		};
		constexpr auto edge = fine::quads_per_side;
		constexpr auto row = fine::vertices_per_side;
		constexpr Border borders[] = {
			{-1, 0, 0, edge * row, 1}, {1, 0, edge * row, 0, 1},
			{0, -1, 0, edge, row}, {0, 1, edge, 0, row},
		};

		for (const auto& border : borders)
		{
			const CellId adjacent{cell.id.x + border.dx, cell.id.z + border.dz};
			if (coverage(shard).offset(adjacent))
				continue; // PagedReader already checked edges inside this shard.
			auto* neighbor = shard_for(adjacent);
			if (!neighbor)
				continue;

			fine::Cell remote;
			const auto status = neighbor->read_vertex_record(adjacent, remote);
			if (status != Status::ok)
				return status;
			for (int i = 0; i <= edge; ++i)
			{
				const auto local_y = cell.vertices[border.local_first + i * border.stride].y;
				const auto remote_y = remote.vertices[border.remote_first + i * border.stride].y;
				if (detail::float_bits(local_y) != detail::float_bits(remote_y))
					return Status::invalid_format;
			}
		}
		return Status::ok;
	}

public:
	Status mount(const std::filesystem::path& terrain_path, const std::filesystem::path& lod_path)
	{
		auto candidate = std::make_unique<PagedReader>();
		const auto status = candidate->open(terrain_path, lod_path);
		if (status != Status::ok)
			return status;

		const auto& incoming = coverage(*candidate);
		for (const auto& shard : shards_)
		{
			const auto& existing = coverage(*shard);
			const bool overlap = incoming.first.x <= existing.last.x && existing.first.x <= incoming.last.x &&
				incoming.first.z <= existing.last.z && existing.first.z <= incoming.last.z;
			if (overlap || incoming.origin_x != existing.origin_x || incoming.origin_z != existing.origin_z)
				return Status::invalid_format;
		}
		shards_.push_back(std::move(candidate));
		return Status::ok;
	}

	const fine::PackageIndex* index_for(CellId id) const
	{
		const auto* shard = shard_for(id);
		return shard ? &coverage(*shard) : nullptr;
	}

	std::optional<fine::TriangleId> owner(double x, double z) const
	{
		if (!fine::detail::finite_coordinate(x) || !fine::detail::finite_coordinate(z))
			return {};

		// Standalone packages include the maximum edge. For a world query
		// exclude each shard's maximum so east/north ownership is independent
		// of mount order, and an uncovered boundary has no owner.
		for (const auto& shard : shards_)
		{
			const auto& index = coverage(*shard);
			if (x < fine::detail::cell_origin(index.origin_x, index.last.x) + fine::cell_side &&
				z < fine::detail::cell_origin(index.origin_z, index.last.z) + fine::cell_side)
			{
				const auto hit = index.owner(x, z);
				if (hit)
					return hit;
			}
		}
		return {};
	}

	Status read_cell(CellId id, fine::Cell& result)
	{
		auto* shard = shard_for(id);
		if (!shard)
			return shards_.empty() ? Status::not_open : Status::missing_cell;
		fine::Cell cell;
		auto status = shard->read_cell(id, cell);
		if (status == Status::ok)
			status = check_shared_borders(*shard, cell);
		if (status == Status::ok)
			result = cell;
		return status;
	}

	Status read_proxy(CellId id, Proxy& result)
	{
		auto* shard = shard_for(id);
		if (!shard)
			return shards_.empty() ? Status::not_open : Status::missing_cell;
		fine::Cell reference;
		Proxy proxy;
		auto status = shard->read_checked_proxy(id, proxy, reference);
		if (status == Status::ok)
			status = check_shared_borders(*shard, reference);
		if (status == Status::ok)
			result = proxy;
		return status;
	}

	std::size_t shard_count() const { return shards_.size(); }

	fine::ReadStats terrain_reads() const { return reads(&PagedReader::terrain_reads); }
	fine::ReadStats proxy_reads() const { return reads(&PagedReader::proxy_reads); }

private:
	fine::ReadStats reads(const fine::ReadStats& (PagedReader::*source)() const) const
	{
		fine::ReadStats total;
		for (const auto& shard : shards_)
		{
			const auto& stats = ((*shard).*source)();
			total.reads += stats.reads;
			total.bytes += stats.bytes;
		}
		return total;
	}
};
}
