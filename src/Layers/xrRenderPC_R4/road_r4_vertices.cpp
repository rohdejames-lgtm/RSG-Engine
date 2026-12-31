#include "road_r4_vertices.h"
#include "road_vertex_pack.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace rsg::road_visual
{
namespace
{
using Vec = std::array<double, 3>;

Vec operator-(const Vec& a, const Vec& b)
{
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}

Vec operator*(const Vec& v, double s)
{
    return {v[0] * s, v[1] * s, v[2] * s};
}

double dot(const Vec& a, const Vec& b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

Vec cross(const Vec& a, const Vec& b)
{
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

Vec widen(const std::array<float, 3>& v)
{
    return {v[0], v[1], v[2]};
}

std::optional<Vec> unit(const Vec& v)
{
    const auto length = std::sqrt(dot(v, v));
    if (!std::isfinite(length) || length <= 0.0)
        return std::nullopt;
    return v * (1.0 / length);
}

std::uint32_t direction_color(const Vec& v, std::uint8_t alpha)
{
    // Same rounding and ARGB word layout as .52 pack_junction_direction.
    const auto encode = [](double x) {
        return static_cast<std::uint32_t>((std::clamp(x, -1.0, 1.0) + 1.0) * 127.5 + 0.5);
    };
    return (std::uint32_t{alpha} << 24) | (encode(v[0]) << 16) | (encode(v[1]) << 8) | encode(v[2]);
}

template<class T>
std::array<double, 2> uv_edge(const std::array<T, 2>& a, const std::array<T, 2>& b)
{
    return {double(b[0]) - a[0], double(b[1]) - a[1]};
}

constexpr double min_sine = 1e-6;

// Reject collapsed UV triangles in both source and shader-visible coordinates.
std::optional<double> uv_determinant(const std::array<double, 2>& a, const std::array<double, 2>& b)
{
    const double determinant = a[0] * b[1] - a[1] * b[0];
    const double scale = std::hypot(a[0], a[1]) * std::hypot(b[0], b[1]);
    if (!std::isfinite(determinant) || std::abs(determinant) <= min_sine * scale)
        return std::nullopt;
    return determinant;
}

bool pack_triangle(const Child& source, const road_pack::Child& packed, std::size_t face_offset,
    R4PackedChild& target)
{
    const auto a = packed.indices[face_offset];
    const auto b = packed.indices[face_offset + 1];
    const auto c = packed.indices[face_offset + 2];
    const auto p1 = widen(source.vertices[b].local_position) - widen(source.vertices[a].local_position);
    const auto p2 = widen(source.vertices[c].local_position) - widen(source.vertices[a].local_position);
    const auto edge1 = unit(p1);
    const auto edge2 = unit(p2);
    if (!edge1 || !edge2)
        return false;
    const auto face_normal = cross(*edge1, *edge2);
    if (dot(face_normal, face_normal) <= min_sine * min_sine)
        return false;

    const auto uv1 = uv_edge(source.vertices[a].uv, source.vertices[b].uv);
    const auto uv2 = uv_edge(source.vertices[a].uv, source.vertices[c].uv);
    const auto determinant = uv_determinant(uv1, uv2);
    const auto packed_a = road_pack::unpack_uv(packed.vertices[a].uv);
    const auto packed_determinant = uv_determinant(uv_edge(packed_a, road_pack::unpack_uv(packed.vertices[b].uv)),
        uv_edge(packed_a, road_pack::unpack_uv(packed.vertices[c].uv)));
    if (!determinant || !packed_determinant || (*determinant < 0) != (*packed_determinant < 0))
        return false;

    // dP/dU and dP/dV. Only the orientation and unit directions are needed.
    const double sign = *determinant < 0 ? -1.0 : 1.0;
    const auto d_u = unit((p1 * uv2[1] - p2 * uv1[1]) * sign);
    const auto d_v = unit((p2 * uv1[0] - p1 * uv2[0]) * sign);
    if (!d_u || !d_v)
        return false;

    for (const auto index : {a, b, c})
    {
        const auto& vertex = packed.vertices[index];
        const auto n = unit(widen(vertex.normal));
        if (!n || dot(face_normal, *n) <= 0.0)
            return false;
        const auto projected_u = *d_u - *n * dot(*d_u, *n);
        if (dot(projected_u, projected_u) <= min_sine * min_sine)
            return false;
        const auto tangent = unit(projected_u);
        if (!tangent)
            return false;
        const auto binormal = cross(*n, *tangent);
        const double v_alignment = dot(binormal, *d_v);
        if (std::abs(v_alignment) <= min_sine)
            return false;

        target.vertices[index] = {vertex.local_position, direction_color(*n, 255),
            direction_color(*tangent, vertex.uv.tangent_alpha),
            direction_color(binormal * (v_alignment < 0 ? -1.0 : 1.0), vertex.uv.binormal_alpha),
            0xffffffffu, vertex.uv.u, vertex.uv.v};
    }
    return true;
}
}

std::optional<R4PackedCell> pack_r4_cell(const Cell& source, unsigned cell_id)
{
    constexpr std::array<std::size_t, road_cell_count> child_counts{5, 8};
    constexpr std::array<std::size_t, road_cell_count> corner_counts{465, 693};
    if (cell_id >= road_cell_count || source.children.size() != child_counts[cell_id])
        return std::nullopt;

    auto remaining_corners = corner_counts[cell_id];
    for (const auto& child : source.children)
    {
        const auto corners = child.vertices.size();
        if (!corners || corners > remaining_corners || child.triangle_indices.size() != corners ||
            corners % 3 != 0 || texture_alias(child.material).empty())
            return std::nullopt;
        remaining_corners -= corners;
    }
    if (remaining_corners != 0)
        return std::nullopt;

    const auto packed = road_pack::pack_cell(source, cell_id);
    if (!packed)
        return std::nullopt;

    R4PackedCell result{packed->origin, {}};
    result.children.reserve(packed->children.size());
    for (std::size_t i = 0; i < packed->children.size(); ++i)
    {
        const auto& child = packed->children[i];
        // The bounded fixture is already corner-split. Refuse shared corners
        // rather than smoothing incompatible charts or silently changing topology.
        std::vector<std::uint8_t> seen(child.vertices.size());
        for (const auto index : child.indices)
        {
            if (seen[index])
                return std::nullopt;
            seen[index] = 1;
        }

        R4PackedChild output{child.material, std::vector<R4Vertex>(child.vertices.size()), child.indices};
        for (std::size_t j = 0; j < child.indices.size(); j += 3)
            if (!pack_triangle(source.children[i], child, j, output))
                return std::nullopt;
        result.children.push_back(std::move(output));
    }
    return result;
}
}
