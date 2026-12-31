#pragma once
#include "../rsg-road-visual-reader-source/road_ogf_reader.h"
#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace rsg::road_pack {
// Residuals are the alpha bytes of tangent and binormal D3DCOLOR, respectively.
struct UV { std::int16_t u, v; std::uint8_t tangent_alpha, binormal_alpha; };
struct Vertex { std::array<float, 3> local_position; std::array<float, 3> normal; UV uv; };
struct Child { road_visual::Material material; std::vector<Vertex> vertices; std::vector<std::uint16_t> indices; };
struct Cell { std::array<double, 3> origin; std::vector<Child> children; };
inline constexpr int common_v_phase = 3400;
std::optional<UV> pack_uv(float u, float v);
std::array<double, 2> unpack_uv(UV uv);
std::optional<Cell> pack_cell(const road_visual::Cell& source, unsigned cell_id);
}
