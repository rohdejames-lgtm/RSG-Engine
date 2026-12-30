#pragma once

namespace rsg_streaming
{
enum class PrototypeMode { none, two_regions, seventeen_regions, offline_check, gpu_check, gpu_timed_check, outlands_check,
	visual_check, pair_check, full_collision_check, matched_walk_check, junction_check, junction_bench, terrain_lod,
	terrain_lod_bench, terrain_lod_distance_check, terrain_lod_3080_ti, outlands_connected_3080_ti };
PrototypeMode requested_mode();
int run_prototype(HINSTANCE instance, int show, PrototypeMode mode);
}
