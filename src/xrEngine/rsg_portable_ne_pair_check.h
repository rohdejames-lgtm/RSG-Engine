#pragma once

#include "rsg_portable_lod.h"
#include <bitset>
#include <ostream>
#include <system_error>

namespace rsg_streaming::portable_ne_pair_check
{
namespace fine = portable_terrain;
namespace lod = portable_lod;

inline constexpr wchar_t flag[] = L"-rsg_streaming_portable_ne_pair_check";
inline constexpr int fixture_side = 32;
inline constexpr int cell_count = fixture_side * fixture_side;
inline constexpr fine::CellId first{984, 954};
inline constexpr fine::CellId last{1015, 985};
inline constexpr std::int32_t origin_x = -2250;
inline constexpr std::int32_t origin_z = -1510;
inline constexpr std::int32_t seam_cell_x = 1000;
inline constexpr std::int64_t seam_world_x = std::int64_t(origin_x) + std::int64_t(seam_cell_x) * fine::cell_side;
inline constexpr std::int64_t seam_first_z = std::int64_t(origin_z) + std::int64_t(first.z) * fine::cell_side;
inline constexpr int seam_point_count = fixture_side * fine::quads_per_side + 1;
inline constexpr int neighbor_count = 2 * fixture_side * (fixture_side - 1);
inline constexpr int tier_pair_count = 4 * neighbor_count;
static_assert(last.x - first.x + 1 == fixture_side && last.z - first.z + 1 == fixture_side);
static_assert(cell_count == 1024 && neighbor_count == 1984 && tier_pair_count == 7936);
static_assert(first.x < seam_cell_x && seam_cell_x <= last.x && seam_world_x == 13750 && seam_point_count == 257);

struct Sample
{
	std::int64_t x, z;
	std::array<std::uint32_t, 2> height_bits; // Fine, proxy.
};

using Edge = std::array<Sample, fine::vertices_per_side>;
struct Edges
{
	Edge west, east, south, north;
};

inline Edges edges_of(const fine::Cell& full, const lod::Proxy& proxy)
{
	Edges edges{};
	for (std::size_t i = 0; i < lod::detail::lattice.size(); ++i)
	{
		const auto point = lod::detail::lattice[i];
		const int ix = point.x / fine::sample_step;
		const int iz = point.z / fine::sample_step;
		const auto& vertex = full.vertices[fine::detail::vertex_index(ix, iz)];
		// The typed same-cell comparison already verified both tiers' local X/Z bits.
		const Sample sample{std::int64_t(full.origin_x) + point.x, std::int64_t(full.origin_z) + point.z,
			{fine::detail::float_bits(vertex.y), fine::detail::float_bits(proxy.vertices[i].y)}};
		if (ix == 0)
			edges.west[iz] = sample;
		if (ix == fine::quads_per_side)
			edges.east[iz] = sample;
		if (iz == 0)
			edges.south[ix] = sample;
		if (iz == fine::quads_per_side)
			edges.north[ix] = sample;
	}
	return edges;
}

inline bool check_edge(const Edge& first_edge, const Edge& second_edge, fine::CellId cell, const char* axis,
	int& pairings, std::ostream& log)
{
	for (std::size_t i = 0; i < first_edge.size(); ++i)
	{
		const auto& a = first_edge[i];
		const auto& b = second_edge[i];
		if (a.x != b.x || a.z != b.z)
		{
			log << "portable_ne_pair_edge_coordinate_failed cell " << cell.x << ' ' << cell.z
				<< " axis " << axis << " sample " << i << '\n';
			return false;
		}
		for (std::size_t from = 0; from < a.height_bits.size(); ++from)
		{
			for (std::size_t to = 0; to < b.height_bits.size(); ++to)
			{
				if (a.height_bits[from] != b.height_bits[to])
				{
					log << "portable_ne_pair_edge_height_failed cell " << cell.x << ' ' << cell.z
						<< " axis " << axis << " sample " << i << " tiers " << from << ' ' << to << '\n';
					return false;
				}
			}
		}
	}
	pairings += 4;
	return true;
}

inline bool expected_coverage(const fine::PackageIndex* index)
{
	return index && index->cell_count == cell_count && index->origin_x == origin_x && index->origin_z == origin_z &&
		index->first.x == first.x && index->first.z == first.z && index->last.x == last.x && index->last.z == last.z;
}

inline bool expected_size(const std::filesystem::path& path, std::uint64_t bytes, const char* tier, std::ostream& log)
{
	std::error_code error;
	if (std::filesystem::is_regular_file(path, error) && std::filesystem::file_size(path, error) == bytes && !error)
		return true;
	log << "portable_ne_pair_input_size_failed tier " << tier << " expected_bytes " << bytes
		<< " filesystem_error " << error.value() << '\n';
	return false;
}

inline int run(const std::filesystem::path& full_path, const std::filesystem::path& proxy_path, std::ostream& log)
{
	// Cap both eager opens before reading package data. Actual reader headers,
	// lengths, offsets and records are independently validated by the native readers.
	if (!expected_size(full_path, fine::header_bytes + std::uint64_t(cell_count) * fine::record_bytes, "fine", log) ||
		!expected_size(proxy_path, lod::header_bytes + std::uint64_t(cell_count) * lod::record_bytes, "proxy", log))
		return 2;

	fine::Reader terrain;
	const auto terrain_status = terrain.open(full_path);
	if (terrain_status != fine::Status::ok)
	{
		log << "portable_ne_pair_fine_open_failed status " << static_cast<int>(terrain_status) << '\n';
		return 2;
	}
	if (!expected_coverage(terrain.index()))
	{
		log << "portable_ne_pair_wrong_fine_coverage\n";
		return 2;
	}

	lod::Reader lod_reader;
	const auto lod_status = lod_reader.open(proxy_path, terrain);
	if (lod_status != fine::Status::ok)
	{
		log << "portable_ne_pair_proxy_open_failed status " << static_cast<int>(lod_status) << '\n';
		return 2;
	}
	const auto* proxy_index = lod_reader.index();
	if (!proxy_index || !expected_coverage(&proxy_index->coverage()))
	{
		log << "portable_ne_pair_wrong_proxy_coverage\n";
		return 2;
	}

	// Walk X-major in package order. Retain only the right edge of each row
	// in the preceding column and the top of the last cell in this column.
	std::array<Edge, fixture_side> previous_east{};
	Edge previous_north{};
	std::bitset<seam_point_count> seam_points;
	int cells = 0, east_edges = 0, north_edges = 0, pairings = 0, seam_edges = 0;
	for (std::int32_t x = first.x; x <= last.x; ++x)
	{
		for (std::int32_t z = first.z; z <= last.z; ++z)
		{
			const fine::CellId id{x, z};
			fine::Cell full;
			lod::Proxy proxy;
			const auto full_status = terrain.read_cell(id, full);
			const auto proxy_status = lod_reader.read_proxy(id, proxy);
			if (full_status != fine::Status::ok || proxy_status != fine::Status::ok)
			{
				log << "portable_ne_pair_cell_read_failed cell " << x << ' ' << z << " statuses "
					<< static_cast<int>(full_status) << ' ' << static_cast<int>(proxy_status) << '\n';
				return 2;
			}
			if (!lod::detail::matches_fine(proxy, full))
			{
				log << "portable_ne_pair_same_cell_failed cell " << x << ' ' << z << '\n';
				return 2;
			}
			++cells;
			const auto edges = edges_of(full, proxy);
			auto& west_neighbor = previous_east[z - first.z];
			if (x != first.x)
			{
				if (!check_edge(west_neighbor, edges.west, {x - 1, z}, "east", pairings, log))
					return 2;
				++east_edges;
			}
			if (z != first.z)
			{
				if (!check_edge(previous_north, edges.south, {x, z - 1}, "north", pairings, log))
					return 2;
				++north_edges;
			}
			if (x == seam_cell_x)
			{
				++seam_edges;
				for (const auto& sample : edges.west)
				{
					const auto delta = sample.z - seam_first_z;
					if (sample.x != seam_world_x || delta < 0 || delta % fine::sample_step != 0 ||
						delta / fine::sample_step >= seam_point_count)
					{
						log << "portable_ne_pair_source_coordinate_failed cell " << x << ' ' << z << '\n';
						return 2;
					}
					seam_points.set(static_cast<std::size_t>(delta / fine::sample_step));
				}
			}
			west_neighbor = edges.east;
			previous_north = edges.north;
		}
	}

	const int neighbors = east_edges + north_edges;
	if (cells != cell_count || east_edges != neighbor_count / 2 || north_edges != neighbor_count / 2 ||
		neighbors != neighbor_count || pairings != tier_pair_count || seam_edges != fixture_side || !seam_points.all())
	{
		log << "portable_ne_pair_counts_failed\n";
		return 2;
	}
	log << "portable_ne_pair_verified cells " << cells << " edges " << neighbors << " east_edges " << east_edges
		<< " north_edges " << north_edges << " tier_pairings " << pairings << " samples_per_edge "
		<< fine::vertices_per_side << " source_seam_x " << seam_world_x << " source_seam_edges " << seam_edges
		<< " source_seam_unique_points " << seam_points.count() << '\n';
	return log ? 0 : 2;
}
}
