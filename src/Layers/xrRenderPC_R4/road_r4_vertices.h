#pragma once

#include "road_ogf_reader.h"

namespace rsg::road_visual
{
// Native static flat record. D3DCOLOR occupies B,G,R,A byte order in memory.
struct R4Vertex
{
    std::array<float, 3> position;
    std::uint32_t normal, tangent, binormal, color;
    std::int16_t u, v;
};

static_assert(sizeof(R4Vertex) == 32 && offsetof(R4Vertex, position) == 0 &&
    offsetof(R4Vertex, normal) == 12 && offsetof(R4Vertex, tangent) == 16 &&
    offsetof(R4Vertex, binormal) == 20 && offsetof(R4Vertex, color) == 24 &&
    offsetof(R4Vertex, u) == 28 && offsetof(R4Vertex, v) == 30);

struct R4PackedChild
{
    Material material;
    std::vector<R4Vertex> vertices;
    std::vector<std::uint16_t> indices;
};

struct R4PackedCell
{
    std::array<double, 3> origin;
    std::vector<R4PackedChild> children;
};

inline constexpr std::size_t road_cell_count = 2;
using RoadOgfPair = std::array<std::vector<std::uint8_t>, road_cell_count>;

// CPU conversion of previously verified, decoded fixture geometry.
std::optional<R4PackedCell> pack_r4_cell(const Cell& source, unsigned cell_id);
}
