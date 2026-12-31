#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace rsg::road_visual
{
inline constexpr std::size_t max_ogf_bytes = 64 * 1024;
inline constexpr std::size_t max_ogf_children = 16;
inline constexpr std::string_view shader_alias = "models\\model";

enum class Material { pavement, shoulder, daylight };

constexpr std::string_view texture_alias(Material material) noexcept
{
    switch (material)
    {
    case Material::pavement: return "wmk\\outlands\\loners_road\\access_asphalt";
    case Material::shoulder: return "wmk\\outlands\\loners_road\\access_gravel";
    case Material::daylight: return "wmk\\outlands\\loners_road\\access_ground";
    }
    return {};
}

struct Vertex
{
    std::array<float, 3> local_position;
    std::array<float, 3> normal;
    std::array<float, 2> uv;
};

struct Child
{
    Material material;
    std::vector<Vertex> vertices;
    std::vector<std::uint16_t> triangle_indices;
};

struct Cell
{
    // The vector index is the OGF child ID.
    std::vector<Child> children;
};

// Call with stable cell bytes already owned by the caller. A successful result owns
// its geometry. Invalid or unsupported input returns nullopt before allocation.
std::optional<Cell> decode(const std::vector<std::uint8_t>& owned_bytes);
}
