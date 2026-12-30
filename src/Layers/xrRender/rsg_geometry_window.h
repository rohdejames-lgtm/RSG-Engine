#pragma once

#include <cstddef>
#include <cstdint>
#include <cmath>
#include <cstring>
#include <string_view>

namespace rsg_geometry
{
struct BufferRange
{
	std::uint64_t offset;
	std::uint32_t elements;
	std::uint32_t stride;
};

struct FileWindow
{
	std::uint64_t offset;
	std::uint64_t bytes;
};

// Shared geometry can live beyond 2 GiB and a visual uses only a slice of it.
// Check the declared whole buffer against its containing file or chunk before
// deriving the slice. Return a window suitable for an independent bounded read.
inline bool select_window(BufferRange buffer, std::uint32_t base, std::uint32_t count,
	std::uint64_t source_bytes, std::uint64_t byte_budget, FileWindow& result)
{
	result = {};
	if (!buffer.stride || !count || base > buffer.elements || count > buffer.elements - base ||
		buffer.offset > source_bytes)
		return false;

	const auto declared_bytes = std::uint64_t(buffer.elements) * buffer.stride;
	const auto window_bytes = std::uint64_t(count) * buffer.stride;
	if (declared_bytes > source_bytes - buffer.offset || window_bytes > byte_budget)
		return false;

	result = {buffer.offset + std::uint64_t(base) * buffer.stride, window_bytes};
	return true;
}

// R4 DrawIndexed uses the visual's base vertex separately from each local
// uint16 index. Repacking the visual sets both draw bases to zero and leaves
// its index bytes untouched.
inline bool valid_local_triangle_indices(const std::uint8_t* data, std::size_t bytes, std::uint32_t vertices)
{
	if (!data || !bytes || bytes % 6 || !vertices)
		return false;
	for (std::size_t offset = 0; offset < bytes; offset += 2)
	{
		const auto index = std::uint32_t(data[offset]) | (std::uint32_t(data[offset + 1]) << 8);
		if (index >= vertices)
			return false;
	}
	return true;
}

struct StaticVisual
{
	std::uint32_t source_id;
	std::uint32_t vertex_count;
	std::uint32_t stride;
	std::uint32_t index_count;
	std::uint32_t declarations;
	float bounds[6];
	float placement[3];
	std::string_view declaration;
	std::string_view material;
	std::string_view vertices;
	std::string_view indices;
};

inline std::uint32_t read_u32(const std::uint8_t* data)
{
	return std::uint32_t(data[0]) | (std::uint32_t(data[1]) << 8) |
		(std::uint32_t(data[2]) << 16) | (std::uint32_t(data[3]) << 24);
}

inline bool valid_static_declaration(std::string_view bytes, std::uint32_t stride)
{
	constexpr std::uint8_t widths[]{4, 8, 12, 16, 4, 4, 4, 8, 4, 4, 8, 4, 8, 4, 4, 4, 8};
	const auto* data = reinterpret_cast<const std::uint8_t*>(bytes.data());
	bool position = false;
	bool texcoord = false;
	std::uint32_t used = 0;
	for (std::size_t i = 0; i < bytes.size(); i += 8)
	{
		const auto* el = data + i;
		const auto stream = std::uint32_t(el[0]) | (std::uint32_t(el[1]) << 8);
		const auto offset = std::uint32_t(el[2]) | (std::uint32_t(el[3]) << 8);
		const auto type = el[4];
		if (i + 8 == bytes.size())
			return stream == 0xff && type == 17 && position && texcoord && used == stride;
		if (stream || type >= sizeof(widths) || el[5] != 0 || offset > stride || widths[type] > stride - offset)
			return false;
		const auto end = offset + widths[type];
		used = used > end ? used : end;
		position |= el[6] == 0 && el[7] == 0 && (type == 2 || type == 3);
		texcoord |= el[6] == 5 && el[7] == 0;
	}
	return false;
}

inline bool read_static_visual(std::string_view file, std::size_t byte_budget, StaticVisual& result)
{
	result = {};
	constexpr std::size_t header = 68;
	if (file.size() < header || file.size() > byte_budget || file.substr(0, 8) != "RSGOGF01")
		return false;

	StaticVisual visual{};
	const auto* data = reinterpret_cast<const std::uint8_t*>(file.data());
	visual.source_id = read_u32(data + 8);
	visual.vertex_count = read_u32(data + 12);
	visual.stride = read_u32(data + 16);
	visual.index_count = read_u32(data + 20);
	visual.declarations = read_u32(data + 24);
	const auto shader_size = read_u32(data + 28);
	if (!visual.vertex_count || visual.vertex_count > 65536 || !visual.stride || visual.stride > 256 ||
		!visual.index_count || visual.index_count % 3 || visual.declarations < 3 || visual.declarations > 32 ||
		!shader_size || shader_size > 512)
		return false;

	const auto read_coordinate = [&data](std::size_t offset)
	{
		const auto packed = read_u32(data + offset);
		float value;
		static_assert(sizeof(value) == sizeof(packed), "float32 geometry format");
		std::memcpy(&value, &packed, sizeof(value));
		return value;
	};
	for (unsigned axis = 0; axis < 3; ++axis)
	{
		const float min = read_coordinate(32 + axis * 4);
		const float max = read_coordinate(44 + axis * 4);
		const float placement = read_coordinate(56 + axis * 4);
		if (!std::isfinite(min) || !std::isfinite(max) || !std::isfinite(placement) || min > max ||
			!std::isfinite(min + placement) || !std::isfinite(max + placement))
			return false;
		visual.bounds[axis] = min;
		visual.bounds[axis + 3] = max;
		visual.placement[axis] = placement;
	}
	const auto declaration_bytes = std::size_t(visual.declarations) * 8;
	const auto vertex_offset = header + declaration_bytes + shader_size;
	FileWindow vertices{}, indices{};
	if (!select_window({vertex_offset, visual.vertex_count, visual.stride}, 0, visual.vertex_count,
		file.size(), byte_budget, vertices) ||
		!select_window({vertices.offset + vertices.bytes, visual.index_count, 2}, 0, visual.index_count,
		file.size(), byte_budget, indices) || indices.offset + indices.bytes != file.size())
		return false;
	visual.declaration = file.substr(header, declaration_bytes);
	visual.material = file.substr(header + declaration_bytes, shader_size);
	visual.vertices = file.substr(std::size_t(vertices.offset), std::size_t(vertices.bytes));
	visual.indices = file.substr(std::size_t(indices.offset), std::size_t(indices.bytes));
	const auto split = visual.material.find('/');
	if (split == std::string_view::npos || split == 0 || split + 1 == visual.material.size())
		return false;
	for (unsigned char ch : visual.material)
		if (ch < 32 || ch == 127)
			return false;
	if (!valid_static_declaration(visual.declaration, visual.stride) ||
		!valid_local_triangle_indices(reinterpret_cast<const std::uint8_t*>(visual.indices.data()),
			visual.indices.size(), visual.vertex_count))
		return false;
	result = visual;
	return true;
}
}
