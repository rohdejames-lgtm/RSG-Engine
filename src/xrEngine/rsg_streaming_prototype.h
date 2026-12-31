#pragma once

#include <array>
#include <string>

namespace rsg_streaming
{
enum class PrototypeMode { none, two_regions, seventeen_regions, offline_check, gpu_check, gpu_timed_check, outlands_check,
	visual_check, pair_check, full_collision_check, matched_walk_check, junction_check, junction_bench, terrain_lod,
	terrain_lod_bench, terrain_lod_distance_check, terrain_lod_3080_ti, outlands_connected_3080_ti, portable_terrain_check,
	portable_collision_check, portable_lod_check, portable_paged_lod_check, portable_world_lod_check, portable_ne_pair_check, wm14_wall_intact_collision_check,
	wm14_open_crossing_collision_check };

using PortablePaths = std::array<std::wstring, 6>;
PrototypeMode requested_mode(PortablePaths& paths);
int run_prototype(HINSTANCE instance, int show, PrototypeMode mode, const PortablePaths& paths);
}
