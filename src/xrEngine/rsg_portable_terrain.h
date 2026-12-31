#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>

namespace rsg_streaming::portable_lod
{
template <class File> class BasicPagedReader;
using PagedReader = BasicPagedReader<std::ifstream>;
}

namespace rsg_streaming::portable_terrain
{
constexpr int quads_per_side = 8;
constexpr int vertices_per_side = quads_per_side + 1;
constexpr int vertex_count = vertices_per_side * vertices_per_side;
constexpr int triangle_count = 2 * quads_per_side * quads_per_side;
constexpr int cell_side = 16;
constexpr int sample_step = 2;
constexpr int header_bytes = 32;
constexpr int cell_header_bytes = 20;
constexpr int vertex_bytes = 12;
constexpr int triangle_bytes = 6;
constexpr int record_bytes = cell_header_bytes + vertex_bytes * vertex_count + triangle_bytes * triangle_count;
constexpr std::uint32_t max_cell_count = 65536;

struct CellId
{
	std::int32_t x, z;
};

struct TriangleId
{
	CellId cell;
	int index;
};

struct Vertex
{
	float x, y, z;
};

struct Cell
{
	CellId id;
	std::int32_t origin_x, origin_y, origin_z;
	std::array<Vertex, vertex_count> vertices;
	std::array<std::array<std::uint16_t, 3>, triangle_count> triangles;
};

struct PackageIndex
{
	std::int32_t origin_x, origin_z;
	CellId first, last;
	std::uint32_t cell_count;

	std::optional<std::uint64_t> offset(CellId cell) const
	{
		if (cell.x < first.x || cell.x > last.x || cell.z < first.z || cell.z > last.z)
			return {};
		const auto height = std::int64_t(last.z) - first.z + 1;
		const auto record = (std::int64_t(cell.x) - first.x) * height + (std::int64_t(cell.z) - first.z);
		return header_bytes + std::uint64_t(record) * record_bytes;
	}

	// The east/north neighbour owns interior borders, even when it has not been read.
	// Only the package's outer maximum stays with the preceding cell and quad.
	std::optional<TriangleId> owner(double x, double z) const;
};

enum class Status { ok, not_open, io_error, invalid_format, cell_limit, missing_cell };

// Bytes returned to the reader, before parsing. OS cache and device I/O are external.
struct ReadStats
{
	std::uint64_t reads = 0;
	std::uint64_t bytes = 0;
};

namespace detail
{
static_assert(sizeof(float) == sizeof(std::uint32_t) && std::numeric_limits<float>::is_iec559,
	"WMCHNK01 requires IEEE-754 binary32 floats");
static_assert(sizeof(double) == sizeof(std::uint64_t) && std::numeric_limits<double>::is_iec559,
	"WMCHNK01 coordinate queries require IEEE-754 binary64 floats");

inline std::uint16_t u16(const unsigned char* p)
{
	return std::uint16_t(unsigned(p[0]) | (unsigned(p[1]) << 8));
}

inline std::uint32_t u32(const unsigned char* p)
{
	return std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8) |
		(std::uint32_t(p[2]) << 16) | (std::uint32_t(p[3]) << 24);
}

inline std::int32_t i32(const unsigned char* p)
{
	const auto bits = u32(p);
	return static_cast<std::int32_t>(bits < 0x80000000u ? std::int64_t(bits) : std::int64_t(bits) - 0x100000000LL);
}

inline std::uint32_t float_bits(float value)
{
	std::uint32_t bits;
	std::memcpy(&bits, &value, sizeof(bits));
	return bits;
}

inline float f32(std::uint32_t bits)
{
	float value;
	std::memcpy(&value, &bits, sizeof(value));
	return value;
}

inline bool finite_coordinate(double value)
{
	std::uint64_t bits;
	std::memcpy(&bits, &value, sizeof(bits));
	return (bits & 0x7ff0000000000000ULL) != 0x7ff0000000000000ULL;
}

inline bool matches_sample(std::uint32_t bits, int sample)
{
	return bits == float_bits(float(sample * sample_step)) || (sample == 0 && bits == 0x80000000u);
}

constexpr int vertex_index(int ix, int iz)
{
	return ix * vertices_per_side + iz;
}

inline std::int64_t cell_origin(std::int32_t grid_origin, std::int32_t cell)
{
	return std::int64_t(grid_origin) + std::int64_t(cell) * cell_side;
}

inline std::int32_t owner_axis(double world, std::int32_t origin, std::int32_t last, int side)
{
	// Boundaries are integers. Floor before subtraction so a point just below a
	// boundary still belongs to the preceding owner if subtraction rounds upward.
	const double owner = std::floor((std::floor(world) - origin) / side);
	return owner > last ? last : static_cast<std::int32_t>(owner);
}

template <class File>
inline bool read_at(File& file, std::uint64_t offset, unsigned char* data, std::size_t size, ReadStats* stats = nullptr)
{
	if (offset > std::uint64_t((std::numeric_limits<std::streamoff>::max)()) ||
		size > std::uint64_t((std::numeric_limits<std::streamsize>::max)()))
		return false;
	file.clear();
	file.seekg(static_cast<std::streamoff>(offset));
	if (!file)
		return false;
	file.read(reinterpret_cast<char*>(data), static_cast<std::streamsize>(size));
	if (stats)
	{
		++stats->reads;
		stats->bytes += static_cast<std::uint64_t>(file.gcount());
	}
	return bool(file);
}

constexpr int vertex_record_bytes = cell_header_bytes + vertex_count * vertex_bytes;

inline Status decode_vertices(const unsigned char* data, const PackageIndex& index, CellId id, Cell& cell)
{
	const CellId stored{i32(data), i32(data + 4)};
	const auto x = i32(data + 8);
	const auto y = i32(data + 12);
	const auto z = i32(data + 16);
	if (stored.x != id.x || stored.z != id.z || x != cell_origin(index.origin_x, id.x) ||
		y != 0 || z != cell_origin(index.origin_z, id.z))
		return Status::invalid_format;

	cell.id = stored;
	cell.origin_x = x;
	cell.origin_y = y;
	cell.origin_z = z;
	data += cell_header_bytes;
	for (int ix = 0; ix < vertices_per_side; ++ix)
	{
		for (int iz = 0; iz < vertices_per_side; ++iz)
		{
			const auto x_bits = u32(data);
			const auto y_bits = u32(data + 4);
			const auto z_bits = u32(data + 8);
			// Match the local lattice, allowing either IEEE zero encoding. Reject NaN
			// and infinity by bits, including when the engine uses fast floating point.
			if (!matches_sample(x_bits, ix) || !matches_sample(z_bits, iz) ||
				(y_bits & 0x7f800000u) == 0x7f800000u)
				return Status::invalid_format;
			cell.vertices[vertex_index(ix, iz)] = {f32(x_bits), f32(y_bits), f32(z_bits)};
			data += vertex_bytes;
		}
	}

	return Status::ok;
}

template <class File>
inline Status read_record(File& file, const PackageIndex& index, CellId id, std::uint64_t offset,
	Cell& cell, ReadStats& stats)
{
	std::array<unsigned char, record_bytes> bytes;
	if (!read_at(file, offset, bytes.data(), bytes.size(), &stats))
		return Status::io_error;
	const auto status = decode_vertices(bytes.data(), index, id, cell);
	if (status != Status::ok)
		return status;

	const auto* data = bytes.data() + vertex_record_bytes;
	for (int ix = 0; ix < quads_per_side; ++ix)
	{
		for (int iz = 0; iz < quads_per_side; ++iz)
		{
			const int sw = vertex_index(ix, iz);
			const int nw = vertex_index(ix, iz + 1);
			const int ne = vertex_index(ix + 1, iz + 1);
			const int se = vertex_index(ix + 1, iz);
			const int first = 2 * (ix * quads_per_side + iz);
			for (int triangle = first; triangle < first + 2; ++triangle)
			{
				const std::array<std::uint16_t, 3> indices{u16(data), u16(data + 2), u16(data + 4)};
				const bool upper = triangle == first;
				// Exact topology establishes bounds, vertex order, +Y winding and stable IDs.
				if (indices[0] != sw || indices[1] != (upper ? nw : ne) || indices[2] != (upper ? ne : se))
					return Status::invalid_format;
				cell.triangles[triangle] = indices;
				data += triangle_bytes;
			}
		}
	}
	return Status::ok;
}
}

inline std::optional<TriangleId> PackageIndex::owner(double x, double z) const
{
	if (!detail::finite_coordinate(x) || !detail::finite_coordinate(z) || x < detail::cell_origin(origin_x, first.x) ||
		x > detail::cell_origin(origin_x, last.x) + cell_side || z < detail::cell_origin(origin_z, first.z) ||
		z > detail::cell_origin(origin_z, last.z) + cell_side)
		return {};
	const CellId cell{detail::owner_axis(x, origin_x, last.x, cell_side),
		detail::owner_axis(z, origin_z, last.z, cell_side)};
	const auto x0 = static_cast<std::int32_t>(detail::cell_origin(origin_x, cell.x));
	const auto z0 = static_cast<std::int32_t>(detail::cell_origin(origin_z, cell.z));
	const int ix = detail::owner_axis(x, x0, quads_per_side - 1, sample_step);
	const int iz = detail::owner_axis(z, z0, quads_per_side - 1, sample_step);
	const double dx = x - (std::int64_t(x0) + ix * sample_step);
	const double dz = z - (std::int64_t(z0) + iz * sample_step);
	return TriangleId{cell, 2 * (ix * quads_per_side + iz) + (dz >= dx ? 0 : 1)};
}

// open verifies every cell and seam. open_paged reads the header and endpoint
// IDs, then verifies each requested cell and its seams before publishing it.
// Keep the source unchanged and use a separate reader per thread.
template <class File>
class BasicReader
{
	File file_;
	PackageIndex index_{};
	bool open_ = false;
	bool paged_ = false;
	ReadStats stats_;
	friend class portable_lod::BasicPagedReader<File>;

	Status validate_index(PackageIndex& index)
	{
		file_.seekg(0, std::ios::end);
		const auto size = file_.tellg();
		if (size < 0)
			return Status::io_error;
		if (size < header_bytes)
			return Status::invalid_format;
		std::array<unsigned char, header_bytes> header;
		auto* bytes = header.data();
		if (!detail::read_at(file_, 0, bytes, header.size(), &stats_))
			return Status::io_error;
		if (std::memcmp(bytes, "WMCHNK01", 8) != 0 || detail::u16(bytes + 8) != 1 ||
			detail::u16(bytes + 10) != header_bytes || detail::u16(bytes + 24) != cell_side ||
			detail::u16(bytes + 26) != sample_step || detail::u32(bytes + 28) != record_bytes)
			return Status::invalid_format;

		index.cell_count = detail::u32(bytes + 12);
		if (index.cell_count > max_cell_count)
			return Status::cell_limit;
		if (index.cell_count == 0 || static_cast<std::uint64_t>(size) != header_bytes + std::uint64_t(index.cell_count) * record_bytes)
			return Status::invalid_format;
		index.origin_x = detail::i32(bytes + 16);
		index.origin_z = detail::i32(bytes + 20);
		if (!detail::read_at(file_, header_bytes, bytes, 8, &stats_))
			return Status::io_error;
		index.first = {detail::i32(bytes), detail::i32(bytes + 4)};
		if (!detail::read_at(file_, header_bytes + std::uint64_t(index.cell_count - 1) * record_bytes, bytes, 8, &stats_))
			return Status::io_error;
		index.last = {detail::i32(bytes), detail::i32(bytes + 4)};
		const auto width = std::int64_t(index.last.x) - index.first.x + 1;
		const auto height = std::int64_t(index.last.z) - index.first.z + 1;
		if (width < 1 || height < 1 || width > index.cell_count || height > index.cell_count ||
			width * height != index.cell_count)
			return Status::invalid_format;

		const auto valid_axis = [](std::int32_t origin, std::int32_t first, std::int32_t last)
		{
			return detail::cell_origin(origin, first) >= (std::numeric_limits<std::int32_t>::min)() &&
				detail::cell_origin(origin, last) <= (std::numeric_limits<std::int32_t>::max)();
		};
		return valid_axis(index.origin_x, index.first.x, index.last.x) &&
			valid_axis(index.origin_z, index.first.z, index.last.z) ? Status::ok : Status::invalid_format;
	}

	Status validate_records(const PackageIndex& index)
	{
		const auto height = std::int64_t(index.last.z) - index.first.z + 1;
		std::array<std::uint32_t, vertices_per_side> previous_north{};
		std::array<unsigned char, vertices_per_side * vertex_bytes> previous_east;
		Cell cell;
		for (std::uint32_t record = 0; record < index.cell_count; ++record)
		{
			const auto row = static_cast<std::size_t>(record % height);
			const CellId id{static_cast<std::int32_t>(index.first.x + record / height),
				static_cast<std::int32_t>(index.first.z + std::int64_t(row))};
			const auto status = detail::read_record(file_, index, id, header_bytes + std::uint64_t(record) * record_bytes, cell, stats_);
			if (status != Status::ok)
				return status;
			const bool has_west = id.x != index.first.x;
			if (has_west)
			{
				// The matching record in the preceding X column is height records back.
				// Read its contiguous east edge while keeping validation memory fixed.
				const auto west_record = header_bytes + std::uint64_t(record - height) * record_bytes;
				constexpr auto east_edge = cell_header_bytes + quads_per_side * vertices_per_side * vertex_bytes;
				if (!detail::read_at(file_, west_record + east_edge, previous_east.data(), previous_east.size(), &stats_))
					return Status::io_error;
			}
			for (int i = 0; i < vertices_per_side; ++i)
			{
				const auto& vertices = cell.vertices;
				const auto west = detail::float_bits(vertices[detail::vertex_index(0, i)].y);
				const auto south = detail::float_bits(vertices[detail::vertex_index(i, 0)].y);
				if ((has_west && west != detail::u32(previous_east.data() + i * vertex_bytes + 4)) ||
					(row != 0 && south != previous_north[i]))
					return Status::invalid_format;
				previous_north[i] = detail::float_bits(vertices[detail::vertex_index(i, quads_per_side)].y);
			}
		}
		return Status::ok;
	}

	Status check_borders(const Cell& cell)
	{
		// Read the minimum contiguous range that contains the matching edge.
		constexpr int max_edge_bytes = quads_per_side * vertices_per_side * vertex_bytes + 4;
		std::array<unsigned char, max_edge_bytes> bytes;
		const auto check = [&](CellId adjacent, int local_first, int remote_first, int stride)
		{
			const auto offset = *index_.offset(adjacent) + cell_header_bytes + remote_first * vertex_bytes + 4;
			const int step = stride * vertex_bytes;
			const auto size = quads_per_side * step + 4;
			if (!detail::read_at(file_, offset, bytes.data(), size, &stats_))
				return Status::io_error;
			for (int i = 0; i < vertices_per_side; ++i)
			{
				if (detail::float_bits(cell.vertices[local_first + i * stride].y) != detail::u32(bytes.data() + i * step))
					return Status::invalid_format;
			}
			return Status::ok;
		};

		const auto id = cell.id;
		constexpr int east = detail::vertex_index(quads_per_side, 0);
		constexpr int north = quads_per_side;
		if (id.x > index_.first.x)
		{
			const auto status = check({id.x - 1, id.z}, 0, east, 1);
			if (status != Status::ok)
				return status;
		}
		if (id.x < index_.last.x)
		{
			const auto status = check({id.x + 1, id.z}, east, 0, 1);
			if (status != Status::ok)
				return status;
		}
		if (id.z > index_.first.z)
		{
			const auto status = check({id.x, id.z - 1}, 0, north, vertices_per_side);
			if (status != Status::ok)
				return status;
		}
		return id.z < index_.last.z ? check({id.x, id.z + 1}, north, 0, vertices_per_side) : Status::ok;
	}

	Status read_vertex_record(CellId id, Cell& reference)
	{
		const auto offset = index_.offset(id);
		if (!offset)
			return Status::missing_cell;
		std::array<unsigned char, detail::vertex_record_bytes> bytes;
		if (!detail::read_at(file_, *offset, bytes.data(), bytes.size(), &stats_))
			return Status::io_error;
		return detail::decode_vertices(bytes.data(), index_, id, reference);
	}

	Status read_proxy_reference(CellId id, Cell& reference)
	{
		const auto status = read_vertex_record(id, reference);
		return status == Status::ok ? check_borders(reference) : status;
	}

	template <class Path>
	Status open_impl(const Path& path, bool paged)
	{
		open_ = false;
		paged_ = paged;
		stats_ = {};
		if (file_.is_open())
			file_.close();
		file_.open(path, std::ios::binary);
		if (!file_)
			return Status::io_error;
		PackageIndex index;
		auto status = validate_index(index);
		if (status == Status::ok && !paged)
			status = validate_records(index);
		if (status == Status::ok)
		{
			index_ = index;
			open_ = true;
		}
		else
			file_.close();
		return status;
	}

public:
	BasicReader() = default;
	BasicReader(const BasicReader&) = delete;
	BasicReader& operator=(const BasicReader&) = delete;

	Status open(const std::filesystem::path& path) { return open_impl(path, false); }
	template <class Path>
	Status open_paged(const Path& path) { return open_impl(path, true); }
	const ReadStats& read_stats() const { return stats_; }

	const PackageIndex* index() const { return open_ ? &index_ : nullptr; }

	Status read_cell(CellId id, Cell& result)
	{
		if (!open_)
			return Status::not_open;
		const auto offset = index_.offset(id);
		if (!offset)
			return Status::missing_cell;
		Cell cell;
		auto status = detail::read_record(file_, index_, id, *offset, cell, stats_);
		if (status == Status::ok && paged_)
			status = check_borders(cell);
		if (status == Status::ok)
			result = cell;
		return status;
	}
};

using Reader = BasicReader<std::ifstream>;
}
