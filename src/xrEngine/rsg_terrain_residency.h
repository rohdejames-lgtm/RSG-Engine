#pragma once

#include "rsg_portable_terrain.h"

namespace rsg_streaming::terrain_residency
{
namespace fine = portable_terrain;

struct Distances
{
	std::uint32_t full_enter, full_retire, far_visible; // metres
};

struct TileState
{
	bool wanted_full; // Previous plan's full_requested, regardless of readiness.
	bool full_mesh_ready;
	bool full_collision_ready;
	bool proxy_ready;
};

enum class Draw { hidden, proxy, full };

struct Plan
{
	bool full_requested;
	bool keep_full_mesh;
	bool keep_full_collision;
	bool keep_proxy;
	Draw draw;
	bool collision_ready; // Full collision for this cell. Use the fine index for query ownership.
};

namespace detail
{
inline double distance_to_interval(double value, double low, double high)
{
	if (value < low)
		return low - value;
	if (value > high)
		return value - high;
	return 0;
}

inline bool within(double dx, double dz, double radius)
{
	return dx <= radius && dz <= radius && dx * dx + dz * dz <= radius * radius;
}
}

// Evaluate an indexed tile from live X/Z. The caller owns its load queue and
// resource lifetimes, and supplies current readiness after actual activation.
// Apply the render selection before retiring the previously selected mesh.
inline std::optional<Plan> plan(const fine::PackageIndex& index, fine::CellId tile, double player_x, double player_z,
	bool in_view, Distances distances, TileState state)
{
	if (!index.offset(tile) || !fine::detail::finite_coordinate(player_x) || !fine::detail::finite_coordinate(player_z) ||
		distances.full_enter >= distances.full_retire)
		return {};

	const double x0 = static_cast<double>(fine::detail::cell_origin(index.origin_x, tile.x));
	const double z0 = static_cast<double>(fine::detail::cell_origin(index.origin_z, tile.z));
	const auto dx = detail::distance_to_interval(player_x, x0, x0 + fine::cell_side);
	const auto dz = detail::distance_to_interval(player_z, z0, z0 + fine::cell_side);
	const auto radius = state.wanted_full ? distances.full_retire : distances.full_enter;
	const bool full = detail::within(dx, dz, radius);
	const bool visible = in_view && detail::within(dx, dz, distances.far_visible);

	const bool keep_proxy = visible && (!full || !state.full_mesh_ready);
	const bool keep_full_mesh = full || (keep_proxy && !state.proxy_ready && state.full_mesh_ready);
	const bool collision_ready = full && state.full_collision_ready;
	Draw draw = Draw::hidden;
	if (visible)
	{
		if (keep_full_mesh && state.full_mesh_ready)
			draw = Draw::full;
		else if (keep_proxy && state.proxy_ready)
			draw = Draw::proxy;
	}
	return Plan{full, keep_full_mesh, full, keep_proxy, draw, collision_ready};
}
}
