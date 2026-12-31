#pragma once

#include "rsg_portable_lod.h"
#include "rsg_terrain_residency.h"
#include <algorithm>
#include <cmath>
#include <memory>
#include <ostream>
#include <utility>

namespace rsg_streaming::portable_lod_route
{
namespace fine = portable_terrain;
namespace policy = terrain_residency;
using policy::Draw;

inline constexpr wchar_t flag[] = L"-rsg_streaming_portable_lod_check";

inline bool valid_paths(int flag_position, int count, wchar_t* const* arguments, int path_count)
{
	if (flag_position != 1 || count != path_count + 2)
		return false;
	for (int i = 2; i < count; ++i)
		if (!arguments[i][0] || arguments[i][0] == L'-')
			return false;
	return true;
}

inline bool same_cell(fine::CellId a, fine::CellId b)
{
	return a.x == b.x && a.z == b.z;
}

struct Resident
{
	fine::CellId id{};
	std::unique_ptr<fine::Cell> full;
	std::unique_ptr<portable_lod::Proxy> proxy;
	bool wanted_full = false;
	bool pending_proxy = false;
	Draw draw = Draw::hidden;
	bool collision_ready = false;
};

struct Counts
{
	unsigned full_reads = 0, proxy_reads = 0;
	unsigned full_retires = 0, proxy_retires = 0;
	unsigned peak_full = 0, peak_proxy = 0, peak_bytes = 0;
};

constexpr policy::Distances distances{4, 8, 36};
constexpr std::size_t pilot_cells = 8;

// The route advances one sample at a time. A queued resource can publish on
// the next sample; cold visibility bootstraps a proxy before exposing a draw.
template <typename TerrainReader, typename LodReader>
inline bool advance(Resident& tile, double x, double z, const fine::PackageIndex& index,
	TerrainReader& terrain, LodReader& lod, Counts& counts, std::ostream& log)
{
	const auto plan = [&]()
	{
		return policy::plan(index, tile.id, x, z, true, distances,
			{tile.wanted_full, bool(tile.full), bool(tile.full), bool(tile.proxy)});
	};
	const auto request = plan();
	if (!request)
		return false;

	if (request->full_requested && tile.wanted_full && !tile.full)
	{
		auto full = std::make_unique<fine::Cell>();
		const auto status = terrain.read_cell(tile.id, *full);
		if (status != fine::Status::ok)
		{
			log << "lod_full_read_failed " << static_cast<int>(status) << '\n';
			return false;
		}
		tile.full = std::move(full);
		++counts.full_reads;
	}
	if (request->keep_proxy && !tile.proxy && (tile.pending_proxy || request->draw == Draw::hidden))
	{
		auto proxy = std::make_unique<portable_lod::Proxy>();
		const auto status = lod.read_proxy(tile.id, *proxy);
		if (status != fine::Status::ok)
		{
			log << "lod_proxy_read_failed " << static_cast<int>(status) << '\n';
			return false;
		}
		tile.proxy = std::move(proxy);
		++counts.proxy_reads;
	}

	const auto published = *plan();
	tile.wanted_full = published.full_requested;
	tile.draw = published.draw;
	tile.collision_ready = published.collision_ready;
	tile.pending_proxy = published.keep_proxy && !tile.proxy;
	if (!published.keep_full_mesh && tile.full)
	{
		tile.full.reset();
		++counts.full_retires;
	}
	if (!published.keep_proxy && tile.proxy)
	{
		tile.proxy.reset();
		++counts.proxy_retires;
	}

	// A visible draw must resolve to a returned mesh for the requested ID.
	const double x0 = double(fine::detail::cell_origin(index.origin_x, tile.id.x));
	const double z0 = double(fine::detail::cell_origin(index.origin_z, tile.id.z));
	const auto dx = (std::max)({x0 - x, x - (x0 + fine::cell_side), 0.});
	const auto dz = (std::max)({z0 - z, z - (z0 + fine::cell_side), 0.});
	const bool visible = dx * dx + dz * dz <= distances.far_visible * distances.far_visible;
	return visible == (tile.draw != Draw::hidden) &&
		(tile.draw != Draw::full || (tile.full && same_cell(tile.full->id, tile.id))) &&
		(tile.draw != Draw::proxy || (tile.proxy && same_cell(tile.proxy->id, tile.id))) &&
		tile.collision_ready == (tile.wanted_full && bool(tile.full));
}

// Sample the actual WMT triangle selected by the WMT spatial index. The
// proxy can never enter this query. This is a CPU height query.
inline double height(const fine::Cell& cell, int triangle, double x, double z)
{
	const auto& indices = cell.triangles[triangle];
	const auto& a = cell.vertices[indices[0]];
	const auto& b = cell.vertices[indices[1]];
	const auto& c = cell.vertices[indices[2]];
	const double bx = b.x - a.x, bz = b.z - a.z;
	const double cx = c.x - a.x, cz = c.z - a.z;
	const double px = x - cell.origin_x - a.x, pz = z - cell.origin_z - a.z;
	const double area = bx * cz - bz * cx;
	const double u = (px * cz - pz * cx) / area;
	const double v = (bx * pz - bz * px) / area;
	return a.y + u * (double(b.y) - a.y) + v * (double(c.y) - a.y);
}

inline const char* draw_name(Draw draw)
{
	switch (draw)
	{
	case Draw::full: return "full";
	case Draw::proxy: return "proxy";
	case Draw::hidden: return "hidden";
	}
	return "invalid";
}

inline int run(const std::filesystem::path& full_path, const std::filesystem::path& proxy_path, std::ostream& log)
{
	fine::Reader terrain;
	auto status = terrain.open(full_path);
	if (status != fine::Status::ok)
	{
		log << "lod_wmt_open_failed " << static_cast<int>(status) << '\n';
		return 2;
	}
	const auto& index = *terrain.index();
	if (index.cell_count != pilot_cells || index.origin_x != -2250 || index.origin_z != -106 ||
		!same_cell(index.first, {-2, 0}) || !same_cell(index.last, {1, 1}))
	{
		log << "lod_wrong_pilot_coverage\n";
		return 2;
	}
	portable_lod::Reader lod;
	status = lod.open(proxy_path, terrain);
	if (status != fine::Status::ok)
	{
		log << "lod_wml_open_failed " << static_cast<int>(status) << '\n';
		return 2;
	}
	log << "lod_pair_validated WMCHNK01 WMLOD001 cells " << index.cell_count
		<< " origin " << index.origin_x << ' ' << index.origin_z << '\n';

	struct Probe
	{
		const char* name;
		double x;
		Draw focus_draw;
		bool focus_wanted, focus_full;
	};
	// The monitored tile is the west seam tile (-1,0). The path enters the
	// pilot, crosses to Ohio, turns, and returns through the same seam.
	constexpr double z = -103.5;
	constexpr Probe route[]{
		{"far_only", -2284., Draw::proxy, false, false},
		{"enter_package", -2274., Draw::proxy, false, false},
		{"full_pending", -2269., Draw::proxy, true, false},
		{"full_published", -2269., Draw::full, true, true},
		{"east_prefetch", -2253., Draw::full, true, true},
		{"west_first", -2251., Draw::full, true, true},
		{"seam_east_owner", -2250., Draw::full, true, true},
		{"east_diagonal", -2249.5, Draw::full, true, true},
		{"east", -2249., Draw::full, true, true},
		{"proxy_pending", -2241., Draw::full, false, true},
		{"full_retired", -2241., Draw::proxy, false, false},
		{"hysteresis", -2242., Draw::proxy, false, false},
		{"revisit_pending", -2246., Draw::proxy, true, false},
		{"revisit_published", -2246., Draw::full, true, true},
		{"seam_return", -2250., Draw::full, true, true},
		{"west_revisit", -2251., Draw::full, true, true},
		{"culled", -2355., Draw::hidden, false, false},
	};
	std::array<Resident, pilot_cells> tiles;
	std::size_t next = 0;
	for (auto x = index.first.x; x <= index.last.x; ++x)
		for (auto row = index.first.z; row <= index.last.z; ++row)
			tiles[next++].id = {x, row};
	const auto find = [&tiles](fine::CellId id) -> const Resident&
	{
		// Every owner in this prevalidated pilot rectangle is enumerated above.
		return *std::find_if(tiles.begin(), tiles.end(), [id](const Resident& tile) { return same_cell(tile.id, id); });
	};

	const auto fail = [&log](const char* reason, const Probe& probe)
	{
		log << reason << ' ' << probe.name << '\n';
		return 2;
	};
	Counts counts;
	std::optional<double> west_height;
	std::optional<double> seam_height;
	for (const auto& probe : route)
	{
		unsigned full_resident = 0, proxy_resident = 0;
		for (auto& tile : tiles)
		{
			if (!advance(tile, probe.x, z, index, terrain, lod, counts, log))
				return fail("lod_invalid_draw_or_resource_state", probe);
			full_resident += bool(tile.full);
			proxy_resident += bool(tile.proxy);
		}
		const auto& focus = find({-1, 0});
		if (focus.draw != probe.focus_draw || focus.wanted_full != probe.focus_wanted ||
			bool(focus.full) != probe.focus_full)
			return fail("lod_unexpected_focus_state", probe);

		const auto owner = index.owner(probe.x, z);
		const auto proxy_owner = lod.index()->owner(probe.x, z);
		if (bool(owner) != bool(proxy_owner) || (owner && !same_cell(owner->cell, *proxy_owner)))
			return fail("lod_owner_mismatch", probe);
		if (owner)
		{
			const auto& tile = find(owner->cell);
			if (!tile.collision_ready)
				return fail("lod_fine_height_unavailable", probe);
			const double y = height(*tile.full, owner->index, probe.x, z);
			if (probe.x == -2251.)
			{
				if (!same_cell(owner->cell, {-1, 0}) || owner->index != 115 || (west_height && *west_height != y))
					return fail("lod_west_owner_or_height_mismatch", probe);
				west_height = y;
			}
			if (probe.x == -2250.)
			{
				if (!same_cell(owner->cell, {0, 0}) || owner->index != 2 || !focus.full ||
					std::abs(y - height(*focus.full, 115, probe.x, z)) > 0.000001 || (seam_height && *seam_height != y))
					return fail("lod_seam_owner_or_height_mismatch", probe);
				seam_height = y;
			}
			log << "lod_fine_height " << probe.name << " cell " << owner->cell.x << ' ' << owner->cell.z
				<< " triangle " << owner->index << " y " << y << '\n';
		}
		const auto bytes = static_cast<unsigned>(full_resident * sizeof(fine::Cell) + proxy_resident * sizeof(portable_lod::Proxy));
		counts.peak_full = (std::max)(counts.peak_full, full_resident);
		counts.peak_proxy = (std::max)(counts.peak_proxy, proxy_resident);
		counts.peak_bytes = (std::max)(counts.peak_bytes, bytes);
		log << "lod_sample " << probe.name << " xz " << probe.x << ' ' << z << " focus_draw " << draw_name(focus.draw)
			<< " full_requested " << focus.wanted_full << " focus_collision_ready " << focus.collision_ready
			<< " full_resident " << full_resident << " proxy_resident " << proxy_resident << " mesh_bytes " << bytes << '\n';
	}
	if (!west_height || !seam_height || counts.peak_full > 2 || counts.peak_proxy > 7 ||
		counts.full_reads != counts.full_retires || counts.proxy_reads != counts.proxy_retires)
	{
		log << "lod_residency_or_route_failed\n";
		return 2;
	}
	log << "lod_cpu_route_verified focus_cell -1 0 full_reads " << counts.full_reads
		<< " full_retires " << counts.full_retires << " proxy_reads " << counts.proxy_reads
		<< " proxy_retires " << counts.proxy_retires << " peak_full " << counts.peak_full
		<< " peak_proxy " << counts.peak_proxy << " peak_mesh_bytes " << counts.peak_bytes << '\n';
	return log ? 0 : 2;
}
}
