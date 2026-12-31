#pragma once

// Include after the engine or game precompiled header. Requires checked CDB.
#include "rsg_wm14_open_cform_identity.h"
#include "xrCDB.h"
#include "../xrEngine/rsg_ohio_collision_preview.h"
#include "../xrEngine/xrLevel.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <type_traits>

namespace rsg::wm14_wall_intact
{
namespace tail = rsg_streaming::ohio_collision_preview;

enum class Error
{
    none,
    already_ready,
    renderer_sector,
    cform_identity,
    cform_layout,
    cform_vertices,
    cform_indices,
    wmt_or_stock_seam,
    preview_arrays,
    material_preflight,
    checked_tree,
    west_ray,
    east_ray,
    seam_ray,
    seam_box,
    retained_wall,
    crossing_overlay,
    crossing_blocked,
    crossing_ray
};

struct GeometryResult
{
    Error error;
    u32 record = u32(-1);
};

struct CrossingInput
{
    const unsigned char* bytes;
    std::size_t size;
};

namespace detail
{
static_assert(CFORM_CURRENT_VERSION == 4);
static_assert(sizeof(hdrCFORM) == 36 && sizeof(Fvector) == 12 && sizeof(CDB::TRI) == 16);
static_assert(std::is_trivially_copyable_v<hdrCFORM> &&
    std::is_trivially_copyable_v<Fvector> && std::is_trivially_copyable_v<CDB::TRI>);
constexpr u32 final_vertices = tail::stock_vertex_count + static_cast<u32>(tail::tail_vertex_count);
constexpr u32 final_faces = tail::stock_face_count + static_cast<u32>(tail::tail_face_count);
static_assert(final_vertices == 22448162 && final_faces == 31329226);
static_assert(final_vertices <= INT_MAX && final_faces <= INT_MAX / 3);
static_assert(final_vertices <= (std::numeric_limits<std::size_t>::max)() / sizeof(Fvector));
static_assert(final_faces <= (std::numeric_limits<std::size_t>::max)() / sizeof(CDB::TRI));
static_assert(final_faces <= (std::numeric_limits<std::size_t>::max)() / sizeof(u32) / 3);

template <class T>
T Record(const unsigned char* start, u32 index)
{
    T result;
    std::memcpy(&result, start + std::size_t(index) * sizeof(T), sizeof(T));
    return result;
}

inline bool Finite(float value)
{
    // Test the representation so a fast-math build cannot erase the NaN/Inf guard.
    return (tail::fine::detail::float_bits(value) & 0x7f800000u) != 0x7f800000u;
}

inline bool Coordinate(float value, float min, float max)
{
    return Finite(value) && value >= min && value <= max;
}

inline bool Contains(const Fbox& bounds, const Fvector& point)
{
    return Coordinate(point.x, bounds.min.x, bounds.max.x) &&
        Coordinate(point.y, bounds.min.y, bounds.max.y) &&
        Coordinate(point.z, bounds.min.z, bounds.max.z);
}

struct Layout
{
    hdrCFORM header;
    const unsigned char* vertices;
    const unsigned char* faces;
};

inline std::optional<Layout> ParseLayout(const unsigned char* bytes, std::size_t length)
{
    if (!bytes || length < sizeof(hdrCFORM) || length != tail::stock_byte_count)
        return {};
    const auto header = Record<hdrCFORM>(bytes, 0);
    if (header.version != CFORM_CURRENT_VERSION || header.vertcount != tail::stock_vertex_count ||
        header.facecount != tail::stock_face_count)
        return {};

    // Match the checked tree's coordinate cap before consulting the native AABB.
    Fbox limits;
    limits.set(-1.e12f, -1.e12f, -1.e12f, 1.e12f, 1.e12f, 1.e12f);
    const auto& bounds = header.aabb;
    if (!Contains(limits, bounds.min) || !Contains(limits, bounds.max) ||
        bounds.min.x > bounds.max.x || bounds.min.y > bounds.max.y || bounds.min.z > bounds.max.z)
        return {};

    const std::size_t payload = length - sizeof(hdrCFORM);
    if (header.vertcount > payload / sizeof(Fvector))
        return {};
    const std::size_t vertex_bytes = std::size_t(header.vertcount) * sizeof(Fvector);
    const std::size_t face_bytes = payload - vertex_bytes;
    if (face_bytes % sizeof(CDB::TRI) || header.facecount != face_bytes / sizeof(CDB::TRI))
        return {};

    const auto* vertices = bytes + sizeof(hdrCFORM);
    const auto* faces = vertices + vertex_bytes;
    if (reinterpret_cast<std::uintptr_t>(vertices) % alignof(Fvector) ||
        reinterpret_cast<std::uintptr_t>(faces) % alignof(CDB::TRI))
        return {};
    return Layout{header, vertices, faces};
}

inline bool ValidIndices(const CDB::TRI& face, u32 vertex_count)
{
    return face.verts[0] < vertex_count && face.verts[1] < vertex_count && face.verts[2] < vertex_count;
}

constexpr u32 crossing_attribute = 0x0000c050u;
constexpr std::array<u32, 2> crossing_slots{{24946417u, 24946865u}};
constexpr u32 crossing_vertices = 12;
constexpr u32 crossing_faces = 8;
constexpr std::size_t crossing_size = 380;
inline constexpr std::array<unsigned char, 32> crossing_sha256{{
    0x4f, 0xfd, 0xc5, 0xc5, 0x55, 0x91, 0x9e, 0xf0,
    0xda, 0xcb, 0x05, 0x2b, 0x52, 0x17, 0x91, 0x34,
    0xe7, 0xa0, 0xa1, 0x03, 0x53, 0xc1, 0xe8, 0x3a,
    0xd7, 0xb2, 0x0b, 0x9b, 0xdf, 0xe1, 0x41, 0x3f
}};
static_assert(final_vertices + crossing_vertices == 22448174);
static_assert(final_faces + crossing_faces == 31329234);

struct CrossingProbeAttributes
{
    u32 ground = 0;
    u32 wall = crossing_attribute;
};

inline bool MatchesCrossingDigest(const CrossingInput& input)
{
    if (!input.bytes || input.size != crossing_size)
        return false;
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        return false;
    std::array<unsigned char, crossing_sha256.size()> digest{};
    const auto status = BCryptHash(algorithm, nullptr, 0, const_cast<PUCHAR>(input.bytes),
        static_cast<ULONG>(input.size), digest.data(), static_cast<ULONG>(digest.size()));
    return BCryptCloseAlgorithmProvider(algorithm, 0) >= 0 && status >= 0 && digest == crossing_sha256;
}

struct Crossing
{
    std::array<CDB::TRI, crossing_slots.size()> replacements;
    std::array<Fvector, crossing_vertices> vertices;
    std::array<CDB::TRI, crossing_faces> faces;

    void Write(Fvector* first_fine_vertex, CDB::TRI* first_fine_face) const
    {
        std::copy(vertices.begin(), vertices.end(), first_fine_vertex + tail::tail_vertex_count);
        std::copy(faces.begin(), faces.end(), first_fine_face + tail::tail_face_count);
        auto* stock_faces = first_fine_face - tail::stock_face_count;
        for (std::size_t i = 0; i < crossing_slots.size(); ++i)
            stock_faces[crossing_slots[i]] = replacements[i];
    }
};

inline bool ValidCrossingFace(const CDB::TRI& face)
{
    return face.dummy == crossing_attribute && ValidIndices(face, final_vertices + crossing_vertices) &&
        face.verts[0] != face.verts[1] && face.verts[1] != face.verts[2] && face.verts[0] != face.verts[2];
}

inline std::optional<Crossing> ParseCrossing(const CrossingInput& input, const Layout& stock)
{
    constexpr std::size_t header_size = 8 + 7 * sizeof(u32);
    constexpr std::size_t swap_size = sizeof(u32) + 2 * sizeof(CDB::TRI);
    constexpr std::size_t vertices_offset = header_size + crossing_slots.size() * swap_size;
    constexpr std::size_t faces_offset = vertices_offset + crossing_vertices * sizeof(Fvector);
    static_assert(faces_offset + crossing_faces * sizeof(CDB::TRI) == crossing_size);
    constexpr std::array<u32, 7> counts{{tail::stock_vertex_count, tail::stock_face_count,
        static_cast<u32>(tail::tail_vertex_count), static_cast<u32>(tail::tail_face_count),
        static_cast<u32>(crossing_slots.size()), crossing_vertices, crossing_faces}};
    if (!input.bytes || input.size != crossing_size || std::memcmp(input.bytes, "WMCDBOV1", 8) != 0)
        return {};
    for (u32 i = 0; i < counts.size(); ++i)
        if (detail::Record<u32>(input.bytes + 8, i) != counts[i])
            return {};

    Crossing crossing{};
    for (std::size_t i = 0; i < crossing_slots.size(); ++i)
    {
        const auto* swap = input.bytes + header_size + i * swap_size;
        const u32 slot = Record<u32>(swap, 0);
        const auto* original = swap + sizeof(u32);
        if (slot != crossing_slots[i] || slot >= stock.header.facecount ||
            Record<CDB::TRI>(original, 0).dummy != crossing_attribute ||
            std::memcmp(original, stock.faces + std::size_t(slot) * sizeof(CDB::TRI), sizeof(CDB::TRI)) != 0)
            return {};
        crossing.replacements[i] = Record<CDB::TRI>(original, 1);
        if (!ValidCrossingFace(crossing.replacements[i]))
            return {};
    }
    for (u32 i = 0; i < crossing_vertices; ++i)
    {
        crossing.vertices[i] = Record<Fvector>(input.bytes + vertices_offset, i);
        if (!Contains(stock.header.aabb, crossing.vertices[i]))
            return {};
    }
    for (u32 i = 0; i < crossing_faces; ++i)
    {
        crossing.faces[i] = Record<CDB::TRI>(input.bytes + faces_offset, i);
        if (!ValidCrossingFace(crossing.faces[i]))
            return {};
    }
    return crossing;
}

inline tail::Vertex TailVertex(const Fvector& point)
{
    return {point.x, point.y, point.z};
}

template <class Finish>
struct BuildContext
{
    const tail::Tail& geometry;
    Finish& finish;
    const Crossing* crossing;
    bool accepted = false;

    static void Append(Fvector* vertices, CDB::TRI* faces, void* params)
    {
        const auto& context = *static_cast<BuildContext*>(params);
        context.geometry.write_tail(vertices, faces);
        if (context.crossing)
            context.crossing->Write(vertices, faces);
    }

    static void __stdcall FinishArrays(Fvector*, int, CDB::TRI* faces, int count, void* params)
    {
        auto& context = *static_cast<BuildContext*>(params);
        context.accepted = context.finish(faces, static_cast<u32>(count));
    }
};

inline bool Near(float value, float expected)
{
    return Finite(value) && std::fabs(value - expected) < 0.002f;
}

inline Error Probe(const CDB::MODEL& model)
{
    constexpr int west_face = 31329085;
    constexpr int east_seam_face = 1073;
    constexpr int east_companion = 25754387;
    constexpr float seam_z = -103.5f;
    constexpr float ray_y = 165.f;
    constexpr float seam_height = 160.0560684f;

    CDB::COLLIDER probe;
    const auto down = [&](float x)
    {
        probe.ray_query(&model, Fvector().set(x, ray_y, seam_z), Fvector().set(0.f, -1.f, 0.f), 10.f);
    };
    const auto has = [&](int face, auto&& accepts)
    {
        for (const auto& hit : probe.r_vec())
            if (hit.id == face && hit.sector == 0 && hit.dummy == model.get_tris()[face].dummy &&
                accepts(hit))
                return true;
        return false;
    };
    const auto any_range = [](const CDB::RESULT&) { return true; };

    probe.ray_options(CDB::OPT_CULL | CDB::OPT_ONLYNEAREST);
    down(-2251.f);
    if (!has(west_face, [ray_y](const CDB::RESULT& hit) { return Near(ray_y - hit.range, 160.0559387f); }))
        return Error::west_ray;
    down(-2249.5f);
    const auto valid_range = [](const CDB::RESULT& hit)
    {
        return Finite(hit.range) && hit.range >= 0.f && hit.range <= 10.f;
    };
    if (!has(east_seam_face, valid_range) && !has(east_companion, valid_range))
        return Error::east_ray;

    probe.ray_options(CDB::OPT_CULL);
    down(-2250.f);
    const auto at_seam = [ray_y, seam_height](const CDB::RESULT& hit) { return Near(ray_y - hit.range, seam_height); };
    if (!has(east_seam_face, at_seam) || !has(west_face, at_seam))
        return Error::seam_ray;

    probe.box_options(CDB::OPT_FULL_TEST);
    probe.box_query(&model, Fvector().set(-2250.f, seam_height, seam_z), Fvector().set(0.55f, 0.4f, 0.25f));
    if (!has(east_seam_face, any_range) || !has(west_face, any_range))
        return Error::seam_box;

    probe.ray_options(0);
    probe.ray_query(&model, Fvector().set(-2248.f, 161.f, -101.f), Fvector().set(-1.f, 0.f, 0.f), 3.f);
    const auto at_wall = [](const CDB::RESULT& hit) { return Near(hit.range, 1.f); };
    if (!has(24946417, at_wall) && !has(24946865, at_wall))
        return Error::retained_wall;
    return Error::none;
}


inline GeometryResult ProbeCrossing(const CDB::MODEL& model, const CrossingProbeAttributes& attributes)
{
    CDB::COLLIDER probe;
    probe.ray_options(0);
    // Test the exact aperture segment in both directions against every face.
    probe.ray_query(&model, Fvector().set(-2248.f, 161.f, -101.25f), Fvector().set(-1.f, 0.f, 0.f), 4.f);
    if (probe.r_count() != 0)
        return {Error::crossing_blocked, static_cast<u32>(probe.r_vec().front().id)};
    probe.ray_query(&model, Fvector().set(-2252.f, 161.f, -101.25f), Fvector().set(1.f, 0.f, 0.f), 4.f);
    if (probe.r_count() != 0)
        return {Error::crossing_blocked, static_cast<u32>(probe.r_vec().front().id)};

    struct Ray
    {
        Fvector start;
        Fvector direction;
        float limit;
        float range;
        int face;
        u32 attributes;
    };
    const Fvector down = Fvector().set(0.f, -1.f, 0.f);
    const Fvector west = Fvector().set(-1.f, 0.f, 0.f);
    const Fvector inside = Fvector().set(-2253.25f, 161.5f, -101.25f);
    // Check inward winding and the nearest stable ID for both floors, both
    // retained stubs, and the west, south, and north guards respectively.
    const Ray rays[] = {
        {Fvector().set(-2249.5f, 165.f, -101.25f), down, 8.f, 4.671728f, 1074, attributes.ground},
        {Fvector().set(-2253.125f, 165.f, -101.25f), down, 8.f, 4.714480f, 31329071, attributes.ground},
        {Fvector().set(-2248.f, 161.f, -104.f), west, 2.f, 1.f, 24946865, attributes.wall},
        {Fvector().set(-2248.f, 161.f, -98.f), west, 2.f, 1.f, 31329226, attributes.wall},
        {inside, west, 3.f, 2.75f, 31329229, attributes.wall},
        {inside, Fvector().set(0.f, 0.f, -1.f), 2.f, 1.75f, 31329231, attributes.wall},
        {inside, Fvector().set(0.f, 0.f, 1.f), 2.5f, 2.25f, 31329233, attributes.wall},
    };
    probe.ray_options(CDB::OPT_CULL | CDB::OPT_ONLYNEAREST);
    for (const auto& ray : rays)
    {
        probe.ray_query(&model, ray.start, ray.direction, ray.limit);
        if (probe.r_count() != 1)
            return {Error::crossing_ray, static_cast<u32>(ray.face)};
        const auto& hit = probe.r_vec().front();
        if (hit.id != ray.face || hit.dummy != ray.attributes || hit.sector != 0 || !Near(hit.range, ray.range))
            return {Error::crossing_ray, static_cast<u32>(ray.face)};
    }
    return {Error::none};
}

// Callers own the private optional and must discard it on any error.
// The synchronous finish callback may inspect or remap only the copied arrays.
// A remapping crossing callback must also supply its independent probe expectations.
template <class Finish>
GeometryResult PrepareGeometry(const IReader& reader, const std::filesystem::path& wmt_path,
    std::optional<CDB::MODEL>& model_, Fbox& bounds, Finish& finish,
    const CrossingInput* crossing_input = nullptr, const CrossingProbeAttributes* remapped_crossing = nullptr)
{
    if (reader.tell64() != 0 || reader.length64() != tail::stock_byte_count ||
        !reader.pointer() || !CDB::matches_wm14_wall_intact_cform(&reader))
        return {Error::cform_identity};

    const auto* bytes = static_cast<const unsigned char*>(reader.pointer());
    const auto layout = detail::ParseLayout(bytes, static_cast<std::size_t>(reader.length64()));
    if (!layout)
        return {Error::cform_layout};
    const auto& header = layout->header;
    for (u32 i = 0; i < header.vertcount; ++i)
        if (!detail::Contains(header.aabb, detail::Record<Fvector>(layout->vertices, i)))
            return {Error::cform_vertices, i};
    for (u32 i = 0; i < header.facecount; ++i)
        if (!detail::ValidIndices(detail::Record<CDB::TRI>(layout->faces, i), header.vertcount))
            return {Error::cform_indices, i};

    const auto read_stock_face = [&](u32 face_id) -> std::optional<tail::StockTriangle>
    {
        if (face_id >= header.facecount)
            return {};
        const auto face = detail::Record<CDB::TRI>(layout->faces, face_id);
        if (!detail::ValidIndices(face, header.vertcount))
            return {};
        tail::StockTriangle result{};
        result.packed = face.dummy;
        for (std::size_t i = 0; i < result.corners.size(); ++i)
            result.corners[i] = detail::TailVertex(detail::Record<Fvector>(layout->vertices, face.verts[i]));
        return result;
    };

    const tail::StockHeader stock{header.version, header.vertcount, header.facecount,
        tail::stock_byte_count, detail::TailVertex(header.aabb.min), detail::TailVertex(header.aabb.max)};
    const auto geometry = tail::Tail::prepare_after_identity_check(stock, wmt_path, read_stock_face);
    if (!geometry)
        return {Error::wmt_or_stock_seam};

    std::optional<Crossing> crossing;
    if (crossing_input)
    {
        crossing = ParseCrossing(*crossing_input, *layout);
        if (!crossing)
            return {Error::crossing_overlay};
    }
    const u32 added_vertices = static_cast<u32>(tail::tail_vertex_count) + (crossing ? crossing_vertices : 0);
    const u32 added_faces = static_cast<u32>(tail::tail_face_count) + (crossing ? crossing_faces : 0);
    auto& model = model_.emplace();
    BuildContext<Finish> context{*geometry, finish, crossing ? &*crossing : nullptr};
    // These aligned reader pointers are copy-only inputs to build_preview_arrays.
    // It copies the exact prefix, then appends and remaps on this thread.
    if (!model.build_preview_arrays(reinterpret_cast<const Fvector*>(layout->vertices), header.vertcount,
        reinterpret_cast<const CDB::TRI*>(layout->faces), header.facecount,
        added_vertices, added_faces,
        BuildContext<Finish>::Append, BuildContext<Finish>::FinishArrays, &context))
        return {Error::preview_arrays};
    if (!context.accepted)
        return {Error::material_preflight};

    model.build_tree();
    if (!model.preview_tree_ready() || model.get_verts_count() != header.vertcount + added_vertices ||
        model.get_tris_count() != header.facecount + added_faces)
        return {Error::checked_tree};
    const GeometryResult probe = crossing ? ProbeCrossing(model,
        remapped_crossing ? *remapped_crossing : CrossingProbeAttributes{}) : GeometryResult{Probe(model)};
    if (probe.error != Error::none)
        return probe;

    bounds.set(header.aabb);
    return {Error::none};
}
}
}
