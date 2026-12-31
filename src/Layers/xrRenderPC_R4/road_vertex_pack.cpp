#include "road_vertex_pack.h"
#include <cmath>
#include <limits>
#include <utility>

namespace rsg::road_pack {
namespace {
bool pack_component(double value, std::int16_t& integer, std::uint8_t& residual) {
    const double scaled = value * 1024.0;
    if (!std::isfinite(scaled)) return false;
    double whole = std::floor(scaled);
    double fraction = std::round((scaled - whole) * 255.0);
    if (fraction == 255.0) { ++whole; fraction = 0.0; }
    if (whole < (std::numeric_limits<std::int16_t>::min)() ||
        whole > (std::numeric_limits<std::int16_t>::max)()) return false;
    integer = static_cast<std::int16_t>(whole);
    residual = static_cast<std::uint8_t>(fraction);
    return true;
}
}
std::optional<UV> pack_uv(float u, float v) {
    UV out{};
    if (!pack_component(double(u), out.u, out.tangent_alpha) ||
        !pack_component(double(v) - common_v_phase, out.v, out.binormal_alpha)) return std::nullopt;
    return out;
}
std::array<double, 2> unpack_uv(UV uv) {
    return {(double(uv.u) + double(uv.tangent_alpha) / 255.0) / 1024.0,
        (double(uv.v) + double(uv.binormal_alpha) / 255.0) / 1024.0 + common_v_phase};
}
std::optional<Cell> pack_cell(const road_visual::Cell& source, unsigned cell_id) {
    if (cell_id > 1) return std::nullopt;
    Cell result{{cell_id == 0 ? -3498.0 : -3482.0, 0.0, -422.0}, {}};
    result.children.reserve(source.children.size());
    for (const auto& child : source.children) {
        Child packed{child.material, {}, child.triangle_indices};
        packed.vertices.reserve(child.vertices.size());
        for (const auto& vertex : child.vertices) {
            for (float coordinate : vertex.local_position) if (!std::isfinite(coordinate)) return std::nullopt;
            for (float component : vertex.normal) if (!std::isfinite(component)) return std::nullopt;
            auto uv = pack_uv(vertex.uv[0], vertex.uv[1]);
            if (!uv) return std::nullopt;
            packed.vertices.push_back({vertex.local_position, vertex.normal, *uv});
        }
        for (auto index : packed.indices) if (index >= packed.vertices.size()) return std::nullopt;
        if (packed.indices.size() % 3 != 0) return std::nullopt;
        result.children.push_back(std::move(packed));
    }
    return result;
}
}
