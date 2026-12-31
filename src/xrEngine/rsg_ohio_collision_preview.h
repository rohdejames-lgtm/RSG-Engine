#pragma once

#include "rsg_portable_terrain.h"
#include <cstddef>
#include <type_traits>

namespace rsg_streaming::ohio_collision_preview
{
namespace fine = portable_terrain;
using fine::Vertex;

inline constexpr std::uint32_t stock_vertex_count = 22447838;
inline constexpr std::uint32_t stock_face_count = 31328714;
inline constexpr std::uint32_t stock_byte_count = 36 + stock_vertex_count * 12 + stock_face_count * 16;
inline constexpr std::array<fine::CellId, 4> cells{{{-2, 0}, {-2, 1}, {-1, 0}, {-1, 1}}};
inline constexpr std::size_t tail_vertex_count = cells.size() * fine::vertex_count;
inline constexpr std::size_t tail_face_count = cells.size() * fine::triangle_count;
inline constexpr std::uint32_t raw_ground = 0; // CDB::TRI::dummy, material 0 / sector 0
inline constexpr int seam_x = -2250;
inline constexpr int first_z = -106;
static_assert(stock_face_count + tail_face_count - 1 == 31329225);

struct StockHeader
{
    std::uint32_t version, vertices, faces;
    std::uint64_t bytes;
    Vertex min, max;
};

struct StockTriangle
{
    std::array<Vertex, 3> corners;
    std::uint32_t packed;
};

class Tail
{
    std::array<Vertex, tail_vertex_count> vertices_{};
    std::array<std::array<std::uint32_t, 3>, tail_face_count> faces_{};

    Tail() = default;

    static bool contains(const StockHeader& stock, const Vertex& p)
    {
        using fine::detail::finite_coordinate;
        return finite_coordinate(p.x) && finite_coordinate(p.y) && finite_coordinate(p.z) &&
            p.x >= stock.min.x && p.x <= stock.max.x && p.y >= stock.min.y && p.y <= stock.max.y &&
            p.z >= stock.min.z && p.z <= stock.max.z;
    }

    static double normal_y(const Vertex& a, const Vertex& b, const Vertex& c)
    {
        return (double(b.z) - a.z) * (double(c.x) - a.x) -
            (double(b.x) - a.x) * (double(c.z) - a.z);
    }

    const Vertex& seam_sample(std::size_t sample) const
    {
        constexpr std::size_t k = fine::quads_per_side;
        constexpr std::size_t east_edge = k * fine::vertices_per_side;
        const std::size_t cell = sample <= k ? 2 : 3;
        return vertices_[cell * fine::vertex_count + east_edge + sample - (cell == 2 ? 0 : k)];
    }

public:
    // The activation owner must already have pinned the exact CFORM and WMT identities
    // to a wall-intact preview manifest. This is shape validation of those inputs.
    // read_stock_face(id) returns ordered, index-checked corners and the raw attribute.
    template <class ReadStockFace>
    static std::optional<Tail> prepare_after_identity_check(const StockHeader& stock,
        const std::filesystem::path& wmt, ReadStockFace read_stock_face)
    {
        if (stock.version != 4 || stock.vertices != stock_vertex_count || stock.faces != stock_face_count ||
            stock.bytes != stock_byte_count || !contains(stock, stock.min) || !contains(stock, stock.max))
            return {};

        fine::Reader reader;
        if (reader.open_paged(wmt) != fine::Status::ok)
            return {};
        const auto& index = *reader.index();
        if (index.origin_x != seam_x || index.origin_z != first_z || index.first.x != -2 ||
            index.last.x != 1 || index.first.z != 0 || index.last.z != 1 || index.cell_count != 8)
            return {};

        Tail candidate;
        for (std::size_t ordinal = 0; ordinal < cells.size(); ++ordinal)
        {
            fine::Cell cell;
            if (reader.read_cell(cells[ordinal], cell) != fine::Status::ok)
                return {};
            const std::size_t base = ordinal * fine::vertex_count;
            for (std::size_t i = 0; i < cell.vertices.size(); ++i)
            {
                const auto& p = cell.vertices[i];
                const Vertex world{float(double(cell.origin_x) + p.x), float(double(cell.origin_y) + p.y),
                    float(double(cell.origin_z) + p.z)};
                if (!contains(stock, world))
                    return {};
                candidate.vertices_[base + i] = world;
            }
            for (std::size_t i = 0; i < cell.triangles.size(); ++i)
            {
                // Reader guarantees the exact local diagonals and checked indices.
                const auto& t = cell.triangles[i];
                const auto& v = candidate.vertices_;
                if (normal_y(v[base + t[0]], v[base + t[1]], v[base + t[2]]) != 4.0)
                    return {};
                auto& face = candidate.faces_[ordinal * fine::triangle_count + i];
                for (std::size_t corner = 0; corner < face.size(); ++corner)
                    face[corner] = stock_vertex_count + static_cast<std::uint32_t>(base + t[corner]);
            }
        }

        // Each of the 16 stock strips has a seam-edge triangle and its companion.
        for (std::size_t strip = 0; strip < 16; ++strip)
        {
            const auto& south = candidate.seam_sample(strip);
            const auto& north = candidate.seam_sample(strip + 1);
            for (const std::uint32_t run : {1072u, 25754386u})
            {
                const auto face = read_stock_face(run + static_cast<std::uint32_t>(strip));
                if (!face || face->packed != raw_ground ||
                    normal_y(face->corners[0], face->corners[1], face->corners[2]) != 4.0)
                    return {};
                int seam_corners = 0;
                for (const auto& p : face->corners)
                {
                    if (!contains(stock, p) || p.z < south.z || p.z > north.z)
                        return {};
                    if (p.x == seam_x)
                    {
                        const auto& expected = p.z == south.z ? south : north;
                        if (p.z != expected.z ||
                            fine::detail::float_bits(p.y) != fine::detail::float_bits(expected.y))
                            return {};
                        ++seam_corners;
                    }
                    else if (p.x != seam_x + fine::sample_step)
                        return {};
                }
                if (seam_corners != (run == 1072u ? 2 : 1))
                    return {};
            }
        }
        return candidate;
    }

    // Only call with pointers to the reserved tails of unpublished final allocations.
    // Full CDB triangle indices are already rebased. The material callback runs later.
    template <class NativeVertex, class NativeTri>
    void write_tail(NativeVertex* vertices, NativeTri* faces) const
    {
        static_assert(sizeof(NativeVertex) == 12 && std::is_trivially_copyable_v<NativeVertex>);
        static_assert(sizeof(NativeTri) == 16 && std::is_trivially_copyable_v<NativeTri>);
        static_assert(offsetof(NativeTri, dummy) == 12);
        for (std::size_t i = 0; i < vertices_.size(); ++i)
        {
            const auto& p = vertices_[i];
            vertices[i].set(p.x, p.y, p.z);
        }
        for (std::size_t i = 0; i < faces_.size(); ++i)
        {
            for (std::size_t corner = 0; corner < 3; ++corner)
                faces[i].verts[corner] = faces_[i][corner];
            faces[i].dummy = raw_ground;
        }
    }
};
}
