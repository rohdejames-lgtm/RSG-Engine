#include "road_ogf_reader.h"

#include <cstring>
#include <initializer_list>
#include <limits>
#include <utility>

namespace rsg::road_visual
{
namespace
{
constexpr std::uint32_t header_chunk = 1;
constexpr std::uint32_t texture_chunk = 2;
constexpr std::uint32_t vertices_chunk = 3;
constexpr std::uint32_t indices_chunk = 4;
constexpr std::uint32_t children_chunk = 9;
constexpr std::uint32_t description_chunk = 18;
constexpr std::uint8_t ogf_version = 4;
constexpr std::uint8_t normal_visual = 0;
constexpr std::uint8_t hierarchy_visual = 1;
constexpr std::uint32_t xyz_normal_tex1 = 0x112;
constexpr std::size_t vertex_stride = 8 * sizeof(std::uint32_t);

static_assert(sizeof(float) == sizeof(std::uint32_t) &&
    std::numeric_limits<float>::is_iec559);

std::uint16_t little_u16(const std::uint8_t* data)
{
    return static_cast<std::uint16_t>(data[0] | (std::uint16_t{data[1]} << 8));
}

std::uint32_t little_u32(const std::uint8_t* data)
{
    return little_u16(data) | (std::uint32_t{little_u16(data + 2)} << 16);
}

bool finite_word(const std::uint8_t* data)
{
    return (little_u32(data) & 0x7f800000u) != 0x7f800000u;
}

float float_word(const std::uint8_t* data)
{
    const auto bits = little_u32(data);
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

struct Bytes
{
    const std::uint8_t* data = nullptr;
    std::size_t size = 0;

    bool take_chunk(std::uint32_t expected_id, Bytes& payload)
    {
        constexpr std::size_t chunk_header_size = 8;
        if (size < chunk_header_size || little_u32(data) != expected_id)
            return false;

        const auto payload_size = little_u32(data + 4);
        if (payload_size == 0 || payload_size > size - chunk_header_size)
            return false;

        payload = {data + chunk_header_size, payload_size};
        skip(chunk_header_size + payload_size);
        return true;
    }

    bool take_string(std::string_view& value)
    {
        // The exporter stores strings with a trailing NUL.
        if (!size)
            return false;
        const auto* end = static_cast<const std::uint8_t*>(std::memchr(data, 0, size));
        if (!end)
            return false;

        const auto length = static_cast<std::size_t>(end - data);
        value = {reinterpret_cast<const char*>(data), length};
        skip(length + 1);
        return true;
    }

    void skip(std::size_t count)
    {
        data += count;
        size -= count;
    }
};

// The probe reads exactly one packed OGF v4 header. Validate its bounds fields
// too, although the detached CPU result derives no placement from them.
bool read_header(Bytes& visual, std::uint8_t type)
{
    Bytes header;
    if (!visual.take_chunk(header_chunk, header) || header.size != 44 ||
        header.data[0] != ogf_version || header.data[1] != type || little_u16(header.data + 2) != 0)
        return false;

    for (std::size_t offset = 4; offset < header.size; offset += 4)
        if (!finite_word(header.data + offset))
            return false;

    for (std::size_t offset = 4; offset < 16; offset += 4)
        if (float_word(header.data + offset) > float_word(header.data + offset + 12))
            return false;

    return float_word(header.data + 40) >= 0;
}

bool valid_description(Bytes description)
{
    // The road exporter stores four strings with three interleaved 32-bit times.
    std::string_view ignored;
    if (!description.take_string(ignored))
        return false;

    for (int field = 0; field < 3; ++field)
    {
        if (!description.take_string(ignored) || description.size < 4)
            return false;
        description.skip(4);
    }
    return description.size == 0;
}

std::optional<Material> read_material(Bytes texture)
{
    std::string_view name;
    std::string_view shader;
    if (!texture.take_string(name) || !texture.take_string(shader) ||
        texture.size != 0 || shader != shader_alias)
        return std::nullopt;

    for (const auto material : {Material::pavement, Material::shoulder, Material::daylight})
        if (name == texture_alias(material))
            return material;

    return std::nullopt;
}

struct ChildView
{
    Material material{};
    Bytes vertices;
    Bytes indices;
};

bool inspect_child(Bytes visual, ChildView& child)
{
    Bytes texture;
    Bytes vertices;
    Bytes indices;
    if (!read_header(visual, normal_visual) || !visual.take_chunk(texture_chunk, texture) ||
        !visual.take_chunk(vertices_chunk, vertices) || !visual.take_chunk(indices_chunk, indices) ||
        visual.size != 0)
        return false;

    const auto material = read_material(texture);
    if (!material || vertices.size < 8 || indices.size < 4 || little_u32(vertices.data) != xyz_normal_tex1)
        return false;

    const auto vertex_count = little_u32(vertices.data + 4);
    const auto index_count = little_u32(indices.data);
    vertices.skip(8);
    indices.skip(4);

    // Compare against the bounded byte ranges before multiplying or indexing.
    if (!vertex_count || vertices.size % vertex_stride || vertices.size / vertex_stride != vertex_count ||
        !index_count || index_count % 3 || indices.size % 2 || indices.size / 2 != index_count)
        return false;

    for (std::size_t offset = 0; offset < vertices.size; offset += 4)
        if (!finite_word(vertices.data + offset))
            return false;

    for (std::size_t offset = 0; offset < indices.size; offset += 2)
        if (little_u16(indices.data + offset) >= vertex_count)
            return false;

    child = {*material, vertices, indices};
    return true;
}

Child copy_child(const ChildView& view)
{
    Child child;
    child.material = view.material;
    child.vertices.reserve(view.vertices.size / vertex_stride);
    for (std::size_t offset = 0; offset < view.vertices.size; offset += vertex_stride)
    {
        const auto* p = view.vertices.data + offset;
        child.vertices.push_back({
            {float_word(p), float_word(p + 4), float_word(p + 8)},
            {float_word(p + 12), float_word(p + 16), float_word(p + 20)},
            {float_word(p + 24), float_word(p + 28)}});
    }

    child.triangle_indices.reserve(view.indices.size / 2);
    for (std::size_t offset = 0; offset < view.indices.size; offset += 2)
        child.triangle_indices.push_back(little_u16(view.indices.data + offset));

    return child;
}
}

std::optional<Cell> decode(const std::vector<std::uint8_t>& owned_bytes)
{
    if (owned_bytes.empty() || owned_bytes.size() > max_ogf_bytes)
        return std::nullopt;

    Bytes root{owned_bytes.data(), owned_bytes.size()};
    Bytes children;
    Bytes description;
    if (!read_header(root, hierarchy_visual) || !root.take_chunk(children_chunk, children) ||
        !root.take_chunk(description_chunk, description) || root.size != 0 || !valid_description(description))
        return std::nullopt;

    std::array<ChildView, max_ogf_children> views{};
    std::uint32_t child_count = 0;
    while (children.size != 0)
    {
        Bytes visual;
        if (child_count == views.size() || !children.take_chunk(child_count, visual) ||
            !inspect_child(visual, views[child_count]))
            return std::nullopt;

        ++child_count;
    }

    Cell cell;
    cell.children.reserve(child_count);
    for (std::uint32_t index = 0; index < child_count; ++index)
        cell.children.push_back(copy_child(views[index]));

    return std::optional<Cell>{std::move(cell)};
}
}
