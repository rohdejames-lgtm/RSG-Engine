#pragma once

#include "rsg_geometry_window.h"
#include <algorithm>
#include <array>
#include <fstream>
#include <limits>
#include <map>
#include <string>
#include <vector>

namespace rsg_geometry
{
constexpr std::size_t source_visual_budget = 2 * 1024 * 1024;

// Large compiled level payloads remain on disk. Every read is represented by
// an independently checked file window whose size also fits the caller's budget.
class CompiledFile
{
	std::ifstream file_;
	std::uint64_t size_ = 0;

public:
	bool open(const std::string& filename)
	{
		file_.open(filename, std::ios::binary | std::ios::ate);
		const std::streamoff size = file_.tellg();
		if (size <= 0)
			return false;
		size_ = static_cast<std::uint64_t>(size);
		return true;
	}

	std::uint64_t size() const { return size_; }

	bool read(std::uint64_t at, void* dest, std::size_t bytes)
	{
		if (at > size_ || bytes > size_ - at ||
			bytes > static_cast<std::uint64_t>(std::numeric_limits<std::streamsize>::max()))
			return false;
		file_.clear();
		file_.seekg(static_cast<std::streamoff>(at));
		return bool(file_.read(static_cast<char*>(dest), static_cast<std::streamsize>(bytes)));
	}

	bool integer(std::uint64_t at, std::uint32_t& value)
	{
		std::uint8_t bytes[4]{};
		if (!read(at, bytes, sizeof(bytes)))
			return false;
		value = read_u32(bytes);
		return true;
	}

	bool find_chunk(std::uint32_t wanted, FileWindow& result)
	{
		for (std::uint64_t at = 0; at < size_; )
		{
			std::uint8_t header[8]{};
			if (!read(at, header, sizeof(header)))
				return false;
			at += sizeof(header);
			const auto id = read_u32(header);
			std::uint64_t length = read_u32(header + 4);
			if (length == UINT32_MAX)
			{
				std::array<std::uint8_t, 8> wide{};
				if (!read(at, wide.data(), wide.size()))
					return false;
				length = read_u32(wide.data()) | (std::uint64_t(read_u32(wide.data() + 4)) << 32);
				at += wide.size();
			}
			if (length > size_ - at)
				return false;
			if ((id & 0x7fffffff) == wanted)
			{
				result = {at, length};
				return !(id & 0x80000000);
			}
			at += length;
		}
		return false;
	}
};

inline float read_f32(const std::uint8_t* data)
{
	const auto bits = read_u32(data);
	float value = 0;
	std::memcpy(&value, &bits, sizeof(value));
	return value;
}

struct IndexedVisual
{
	std::uint32_t id;
	std::array<float, 6> local_bounds;
	std::uint32_t material;
	std::uint32_t vb, vertex_base, vertex_count;
	std::uint32_t ib, index_base, index_count;
};

class SpatialVisualIndex
{
	static constexpr float cell_size = 128.f;
	static constexpr int max_axis_cells = 64;
	static constexpr std::size_t max_refs = 1024 * 1024;
	using Cell = std::pair<int, int>;
	std::map<Cell, std::vector<std::uint32_t>> cells_;
	std::vector<std::uint32_t> broad_;
	std::vector<IndexedVisual> records_;
	std::array<float, 3> placement_{};

	static int cell(float world) { return int(std::floor(world / cell_size)); }

public:
	const std::array<float, 3>& placement() const { return placement_; }
	std::size_t size() const { return records_.size(); }
	std::size_t cell_count() const { return cells_.size(); }
	std::size_t broad_count() const { return broad_.size(); }

	bool load(const std::string& filename)
	{
		constexpr std::size_t header = 24, record = 56;
		constexpr std::size_t max_bytes = 8 * 1024 * 1024;
		CompiledFile source;
		std::array<std::uint8_t, header> bytes{};
		if (!source.open(filename) || source.size() > max_bytes || !source.read(0, bytes.data(), bytes.size()) ||
			std::memcmp(bytes.data(), "RSGIDX01", 8) != 0)
			return false;
		const auto count = read_u32(bytes.data() + 8);
		if (!count || source.size() != header + std::uint64_t(count) * record)
			return false;

		SpatialVisualIndex candidate;
		for (unsigned axis = 0; axis < 3; ++axis)
		{
			candidate.placement_[axis] = read_f32(bytes.data() + 12 + axis * 4);
			if (!std::isfinite(candidate.placement_[axis]))
				return false;
		}
		std::vector<std::uint8_t> payload(std::size_t(count) * record);
		if (!source.read(header, payload.data(), payload.size()))
			return false;
		candidate.records_.reserve(count);
		std::size_t refs = 0;
		for (std::uint32_t i = 0; i < count; ++i)
		{
			const auto* raw = payload.data() + std::size_t(i) * record;
			IndexedVisual v{};
			v.id = read_u32(raw);
			for (unsigned axis = 0; axis < 3; ++axis)
			{
				v.local_bounds[axis] = read_f32(raw + 4 + axis * 4);
				v.local_bounds[axis + 3] = read_f32(raw + 16 + axis * 4);
				const float min = v.local_bounds[axis] + candidate.placement_[axis];
				const float max = v.local_bounds[axis + 3] + candidate.placement_[axis];
				if (!std::isfinite(min) || !std::isfinite(max) || min > max || min < -1000000.f || max > 1000000.f)
					return false;
			}
			v.material = read_u32(raw + 28);
			v.vb = read_u32(raw + 32);
			v.vertex_base = read_u32(raw + 36);
			v.vertex_count = read_u32(raw + 40);
			v.ib = read_u32(raw + 44);
			v.index_base = read_u32(raw + 48);
			v.index_count = read_u32(raw + 52);
			if (!v.vertex_count || !v.index_count)
				return false;
			candidate.records_.push_back(v);
			const int min_x = cell(v.local_bounds[0] + candidate.placement_[0]);
			const int max_x = cell(v.local_bounds[3] + candidate.placement_[0]);
			const int min_z = cell(v.local_bounds[2] + candidate.placement_[2]);
			const int max_z = cell(v.local_bounds[5] + candidate.placement_[2]);
			const int cols = max_x - min_x + 1, rows = max_z - min_z + 1;
			if (cols > max_axis_cells || rows > max_axis_cells || cols * rows > 16)
			{
				candidate.broad_.push_back(i);
				continue;
			}
			if (std::size_t(cols * rows) > max_refs - refs)
				return false;
			for (int x = min_x; x <= max_x; ++x)
				for (int z = min_z; z <= max_z; ++z)
					candidate.cells_[{x, z}].push_back(i);
			refs += std::size_t(cols * rows);
		}
		*this = std::move(candidate);
		return true;
	}

	std::vector<const IndexedVisual*> nearby(float x, float z, float radius, std::size_t limit) const
	{
		if (!std::isfinite(x) || !std::isfinite(z) || !std::isfinite(radius) || radius < 0.f ||
			std::abs(x) > 1000000.f || std::abs(z) > 1000000.f || radius > cell_size * 4 || limit > 64)
			return {};
		struct Match { std::uint32_t slot; float distance; float area; };
		std::vector<Match> matches;
		std::vector<bool> seen(records_.size());
		const auto visit = [&](std::uint32_t slot)
		{
			if (seen[slot])
				return;
			seen[slot] = true;
			const auto& v = records_[slot];
			const auto& bb = v.local_bounds;
			const float lx = x - placement_[0], lz = z - placement_[2];
			const float dx = lx - std::clamp(lx, bb[0], bb[3]), dz = lz - std::clamp(lz, bb[2], bb[5]);
			const float distance = dx * dx + dz * dz;
			if (distance <= radius * radius)
				matches.push_back({slot, distance, (bb[3] - bb[0]) * (bb[5] - bb[2])});
		};
		for (int cx = cell(x - radius); cx <= cell(x + radius); ++cx)
			for (int cz = cell(z - radius); cz <= cell(z + radius); ++cz)
			{
				const auto found = cells_.find({cx, cz});
				if (found != cells_.end())
					for (auto slot : found->second)
						visit(slot);
			}
		for (auto slot : broad_)
			visit(slot);
		const auto kept = std::min(limit, matches.size());
		std::partial_sort(matches.begin(), matches.begin() + kept, matches.end(), [](const Match& a, const Match& b)
		{
			if (a.distance != b.distance)
				return a.distance < b.distance;
			if (a.area != b.area)
				return a.area < b.area;
			return a.slot < b.slot;
		});
		std::vector<const IndexedVisual*> result;
		result.reserve(kept);
		for (std::size_t i = 0; i < kept; ++i)
			result.push_back(&records_[matches[i].slot]);
		return result;
	}
};

class LevelGeometrySource
{
	struct VertexBuffer
	{
		BufferRange range;
		std::string declaration;
	};

	CompiledFile geometry_;
	std::vector<VertexBuffer> vertices_;
	std::vector<BufferRange> indices_;
	std::vector<std::string> shaders_;

	bool load_buffers(FileWindow window, bool vertices)
	{
		const auto end = window.offset + window.bytes;
		auto at = window.offset;
		const auto integer = [&](std::uint32_t& value)
		{
			if (at > end || end - at < 4 || !geometry_.integer(at, value))
				return false;
			at += 4;
			return true;
		};
		std::uint32_t count = 0;
		if (!integer(count) || !count || count > 65536)
			return false;
		constexpr std::uint8_t widths[]{4, 8, 12, 16, 4, 4, 4, 8, 4, 4, 8, 4, 8, 4, 4, 4, 8};
		for (std::uint32_t i = 0; i < count; ++i)
		{
			std::uint32_t stride = vertices ? 0 : 2;
			std::string declaration;
			if (vertices)
			{
				bool terminated = false;
				for (unsigned n = 0; n < 65 && !terminated; ++n)
				{
					std::uint8_t element[8]{};
					if (at > end || end - at < sizeof(element) || !geometry_.read(at, element, sizeof(element)))
						return false;
					const auto stream = std::uint32_t(element[0]) | (std::uint32_t(element[1]) << 8);
					const auto offset = std::uint32_t(element[2]) | (std::uint32_t(element[3]) << 8);
					const auto type = element[4];
					at += sizeof(element);
					declaration.append(reinterpret_cast<const char*>(element), sizeof(element));
					terminated = stream == 0xff && type == 17;
					if (!terminated)
					{
						if (stream || type >= sizeof(widths))
							return false;
						stride = std::max(stride, offset + widths[type]);
					}
				}
				if (!terminated || !stride)
					return false;
			}
			std::uint32_t elements = 0;
			if (!integer(elements) || std::uint64_t(elements) * stride > end - at)
				return false;
			const BufferRange range{at, elements, stride};
			if (vertices)
				vertices_.push_back({range, std::move(declaration)});
			else
				indices_.push_back(range);
			at += std::uint64_t(elements) * stride;
		}
		return at == end;
	}

	bool load_materials(const std::string& level)
	{
		CompiledFile file;
		FileWindow chunk{};
		if (!file.open(level) || !file.find_chunk(2, chunk) || chunk.bytes < 4 || chunk.bytes > 8 * 1024 * 1024)
			return false;
		std::string data(std::size_t(chunk.bytes), '\0');
		if (!file.read(chunk.offset, data.data(), data.size()))
			return false;
		const auto count = read_u32(reinterpret_cast<const std::uint8_t*>(data.data()));
		if (!count || count > 65536)
			return false;
		std::size_t at = 4;
		for (std::uint32_t i = 0; i < count; ++i)
		{
			const auto end = data.find('\0', at);
			if (end == std::string::npos || end - at > 512)
				return false;
			shaders_.push_back(data.substr(at, end - at));
			at = end + 1;
		}
		return at == data.size();
	}

public:
	bool open(const std::string& level)
	{
		FileWindow vb{}, ib{};
		return geometry_.open(level + ".geom") && geometry_.find_chunk(9, vb) && geometry_.find_chunk(10, ib) &&
			load_buffers(vb, true) && load_buffers(ib, false) && load_materials(level);
	}

	bool read_visual(const IndexedVisual& record, const std::array<float, 3>& placement,
		std::string& vertex_data, std::string& index_data, StaticVisual& visual)
	{
		visual = {};
		if (record.vb >= vertices_.size() || record.ib >= indices_.size() || record.material >= shaders_.size())
			return false;
		const auto& vb = vertices_[record.vb];
		const auto& material = shaders_[record.material];
		const auto split = material.find('/');
		if (split == std::string::npos || split == 0 || split + 1 == material.size() ||
			vb.range.stride > 256 || record.vertex_count > 65536 ||
			!valid_static_declaration(vb.declaration, vb.range.stride))
			return false;
		FileWindow vw{}, iw{};
		if (!select_window(vb.range, record.vertex_base, record.vertex_count, geometry_.size(), source_visual_budget, vw) ||
			!select_window(indices_[record.ib], record.index_base, record.index_count, geometry_.size(),
				source_visual_budget - vw.bytes, iw))
			return false;
		vertex_data.resize(std::size_t(vw.bytes));
		index_data.resize(std::size_t(iw.bytes));
		if (!geometry_.read(vw.offset, vertex_data.data(), vertex_data.size()) ||
			!geometry_.read(iw.offset, index_data.data(), index_data.size()) ||
			!valid_local_triangle_indices(reinterpret_cast<const std::uint8_t*>(index_data.data()), index_data.size(),
				record.vertex_count))
			return false;
		visual.source_id = record.id;
		visual.vertex_count = record.vertex_count;
		visual.stride = vb.range.stride;
		visual.index_count = record.index_count;
		visual.declarations = std::uint32_t(vb.declaration.size() / 8);
		std::copy(record.local_bounds.begin(), record.local_bounds.end(), visual.bounds);
		std::copy(placement.begin(), placement.end(), visual.placement);
		visual.declaration = vb.declaration;
		visual.material = material;
		visual.vertices = vertex_data;
		visual.indices = index_data;
		return true;
	}
};
}
