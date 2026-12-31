#pragma once

#include "r4_road_geometry.h"
#include "r4_road_materials.h"

namespace rsg::road_visual
{
struct R4RoadPilotFrame
{
    bool enabled;
    const IGame_Level* approved_level;
    u32 approved_frame;
};

struct R4RoadPilotInputs
{
    const RoadOgfPair& ogf;
    const RoadDds& dds;
    const ref_shader& stock_flat_donor;
};

struct R4RoadPilotResult
{
    HRESULT status;
    std::array<u32, road_cell_count> draws{};
    std::array<u32, road_cell_count> triangles{};
};

// Immediate main G-buffer only. The level owner calls this once for the
// authorized frame and keeps the input bytes and donor alive through return.
// Every private resource is released before return, including on failure.
[[nodiscard]] R4RoadPilotResult draw_road_pilot_frame(CBackend& commands,
    const R4RoadPilotFrame& frame, const R4RoadPilotInputs* inputs);
}
