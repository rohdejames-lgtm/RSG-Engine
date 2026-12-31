#pragma once

#include "rsg_portable_terrain.h"

namespace rsg_streaming::portable_lod
{
namespace fine = portable_terrain;
using fine::CellId;
using fine::Status;
using fine::Vertex;

constexpr int header_bytes = 32;
constexpr int cell_header_bytes = 20;
constexpr int interior_step = 4;
constexpr int vertex_count = 41;
constexpr int triangle_count = 48;
constexpr int record_bytes = cell_header_bytes + vertex_count * fine::vertex_bytes + triangle_count * fine::triangle_bytes;
static_assert(record_bytes == 800 && fine::cell_side == 16 && fine::sample_step == 2, "WMLOD001 layout");

// Render mesh only. Collision queries retain the full-detail package and its owners.
struct Proxy
{
	CellId id;
	std::int32_t origin_x, origin_y, origin_z;
	std::array<Vertex, vertex_count> vertices;
	std::array<std::array<std::uint16_t, 3>, triangle_count> triangles;
};

class PackageIndex
{
	fine::PackageIndex cells_;
	template <class File> friend class BasicReader;

	explicit PackageIndex(const fine::PackageIndex& cells) : cells_(cells) {}

public:
	const fine::PackageIndex& coverage() const { return cells_; }

	std::optional<std::uint64_t> offset(CellId cell) const
	{
		const auto fine_offset = cells_.offset(cell);
		if (!fine_offset)
			return {};
		const auto ordinal = (*fine_offset - fine::header_bytes) / fine::record_bytes;
		return header_bytes + ordinal * record_bytes;
	}

	std::optional<CellId> owner(double x, double z) const
	{
		const auto owner = cells_.owner(x, z);
		if (!owner)
			return {};
		return owner->cell;
	}
};

namespace detail
{
using fine::detail::cell_origin;
using fine::detail::float_bits;
using fine::detail::f32;
using fine::detail::i32;
using fine::detail::read_at;
using fine::detail::u16;
using fine::detail::u32;

struct Sample
{
	int x, z;
};

constexpr auto samples()
{
	std::array<Sample, vertex_count> result{};
	int index = 0;
	for (int x = 0; x <= fine::cell_side; x += fine::sample_step)
	{
		for (int z = 0; z <= fine::cell_side; z += fine::sample_step)
		{
			const bool border = x == 0 || x == fine::cell_side || z == 0 || z == fine::cell_side;
			if (border || (x % interior_step == 0 && z % interior_step == 0))
				result[index++] = {x, z};
		}
	}
	return result;
}

constexpr auto lattice = samples();

inline bool perimeter_edge(Sample a, Sample b)
{
	constexpr int side = fine::cell_side;
	constexpr int step = fine::sample_step;
	return (a.x == 0 && b.x == 0 && b.z - a.z == step) ||
		(a.z == side && b.z == side && b.x - a.x == step) ||
		(a.x == side && b.x == side && a.z - b.z == step) ||
		(a.z == 0 && b.z == 0 && a.x - b.x == step);
}

inline bool valid_topology(const Proxy& proxy)
{
	std::array<std::array<bool, vertex_count>, vertex_count> edges{};
	std::array<bool, vertex_count> used{};
	for (const auto& triangle : proxy.triangles)
	{
		for (const auto vertex : triangle)
		{
			if (vertex >= vertex_count)
				return false;
			used[vertex] = true;
		}

		const auto a = lattice[triangle[0]];
		const auto b = lattice[triangle[1]];
		const auto c = lattice[triangle[2]];
		if ((b.z - a.z) * (c.x - a.x) - (b.x - a.x) * (c.z - a.z) <= 0)
			return false;

		for (int i = 0; i < 3; ++i)
		{
			auto& edge = edges[triangle[i]][triangle[(i + 1) % 3]];
			if (edge)
				return false;
			edge = true;
		}
	}

	// All interior edges cancel as directed edges. The remaining boundary is the
	// cell perimeter, so winding is one inside. Positive winding on every triangle
	// then implies there are no gaps or overlapping triangle interiors.
	for (int a = 0; a < vertex_count; ++a)
	{
		if (!used[a])
			return false;
		for (int b = a + 1; b < vertex_count; ++b)
		{
			const bool forward_border = perimeter_edge(lattice[a], lattice[b]);
			const bool reverse_border = perimeter_edge(lattice[b], lattice[a]);
			if (forward_border || reverse_border)
			{
				if (edges[a][b] != forward_border || edges[b][a] != reverse_border)
					return false;
			}
			else if (edges[a][b] != edges[b][a])
				return false;
		}
	}
	return true;
}

template <class File>
inline Status read_record(File& file, const PackageIndex& index, CellId id, std::uint64_t offset, Proxy& proxy, fine::ReadStats& stats)
{
	std::array<unsigned char, record_bytes> bytes;
	if (!read_at(file, offset, bytes.data(), bytes.size(), &stats))
		return Status::io_error;

	const auto* data = bytes.data();
	const CellId stored{i32(data), i32(data + 4)};
	const auto x = i32(data + 8);
	const auto y = i32(data + 12);
	const auto z = i32(data + 16);
	const auto& coverage = index.coverage();
	if (stored.x != id.x || stored.z != id.z || x != cell_origin(coverage.origin_x, id.x) ||
		y != 0 || z != cell_origin(coverage.origin_z, id.z))
		return Status::invalid_format;

	proxy.id = stored;
	proxy.origin_x = x;
	proxy.origin_y = y;
	proxy.origin_z = z;
	data += cell_header_bytes;
	for (int i = 0; i < vertex_count; ++i, data += fine::vertex_bytes)
	{
		const auto x_bits = u32(data);
		const auto y_bits = u32(data + 4);
		const auto z_bits = u32(data + 8);
		if (!fine::detail::matches_sample(x_bits, lattice[i].x / fine::sample_step) ||
			!fine::detail::matches_sample(z_bits, lattice[i].z / fine::sample_step) ||
			(y_bits & 0x7f800000u) == 0x7f800000u)
			return Status::invalid_format;
		proxy.vertices[i] = {f32(x_bits), f32(y_bits), f32(z_bits)};
	}

	for (auto& triangle : proxy.triangles)
	{
		triangle = {u16(data), u16(data + 2), u16(data + 4)};
		data += fine::triangle_bytes;
	}
	return valid_topology(proxy) ? Status::ok : Status::invalid_format;
}

inline bool matches_fine(const Proxy& proxy, const fine::Cell& full)
{
	for (int i = 0; i < vertex_count; ++i)
	{
		const auto point = lattice[i];
		const auto& full_vertex = full.vertices[fine::detail::vertex_index(point.x / fine::sample_step, point.z / fine::sample_step)];
		const auto& proxy_vertex = proxy.vertices[i];
		if (float_bits(full_vertex.x) != float_bits(proxy_vertex.x) || float_bits(full_vertex.y) != float_bits(proxy_vertex.y) ||
			float_bits(full_vertex.z) != float_bits(proxy_vertex.z))
			return false;
	}
	return true;
}
}

// A file must stay unchanged while open. Use a separate reader per thread.
// Opening checks every proxy against the corresponding accepted full-detail cell.
template <class File>
class BasicReader
{
	File file_;
	std::optional<PackageIndex> index_;
	fine::ReadStats stats_;
	friend class BasicPagedReader<File>;

	Status validate_index(const PackageIndex& index)
	{
		file_.seekg(0, std::ios::end);
		const auto size = file_.tellg();
		if (size < 0)
			return Status::io_error;
		const auto& cells = index.coverage();
		if (static_cast<std::uint64_t>(size) != header_bytes + std::uint64_t(cells.cell_count) * record_bytes)
			return Status::invalid_format;

		std::array<unsigned char, header_bytes> header;
		if (!detail::read_at(file_, 0, header.data(), header.size(), &stats_))
			return Status::io_error;
		const auto* bytes = header.data();
		if (std::memcmp(bytes, "WMLOD001", 8) != 0 || detail::u16(bytes + 8) != 1 ||
			detail::u16(bytes + 10) != header_bytes || detail::u32(bytes + 12) != cells.cell_count ||
			detail::i32(bytes + 16) != cells.origin_x || detail::i32(bytes + 20) != cells.origin_z ||
			detail::u16(bytes + 24) != fine::cell_side || detail::u16(bytes + 26) != interior_step ||
			detail::u32(bytes + 28) != record_bytes)
			return Status::invalid_format;

		return Status::ok;
	}

	Status check_endpoints(const PackageIndex& index)
	{
		for (const auto id : {index.coverage().first, index.coverage().last})
		{
			std::array<unsigned char, 8> bytes;
			if (!detail::read_at(file_, *index.offset(id), bytes.data(), bytes.size(), &stats_))
				return Status::io_error;
			if (detail::i32(bytes.data()) != id.x || detail::i32(bytes.data() + 4) != id.z)
				return Status::invalid_format;
		}
		return Status::ok;
	}

	Status validate_records(const PackageIndex& index, fine::BasicReader<File>& terrain)
	{
		const auto& cells = index.coverage();
		for (std::int64_t x = cells.first.x; x <= cells.last.x; ++x)
		{
			for (std::int64_t z = cells.first.z; z <= cells.last.z; ++z)
			{
				const CellId id{static_cast<std::int32_t>(x), static_cast<std::int32_t>(z)};
				Proxy proxy;
				const auto status = detail::read_record(file_, index, id, *index.offset(id), proxy, stats_);
				if (status != Status::ok)
					return status;

				fine::Cell full;
				const auto fine_status = terrain.read_cell(id, full);
				if (fine_status != Status::ok)
					return fine_status;
				if (!detail::matches_fine(proxy, full))
					return Status::invalid_format;
			}
		}
		return Status::ok;
	}

	template <class Path>
	Status open_impl(const Path& path, fine::BasicReader<File>& terrain, bool paged)
	{
		index_.reset();
		stats_ = {};
		if (file_.is_open())
			file_.close();
		const auto* coverage = terrain.index();
		if (!coverage)
			return Status::not_open;

		file_.open(path, std::ios::binary);
		if (!file_)
			return Status::io_error;
		const PackageIndex index(*coverage);
		auto status = validate_index(index);
		if (status == Status::ok)
			status = paged ? check_endpoints(index) : validate_records(index, terrain);
		if (status == Status::ok)
			index_ = index;
		else
			file_.close();
		return status;
	}

public:
	BasicReader() = default;
	BasicReader(const BasicReader&) = delete;
	BasicReader& operator=(const BasicReader&) = delete;

	Status open(const std::filesystem::path& path, fine::BasicReader<File>& terrain) { return open_impl(path, terrain, false); }
	const fine::ReadStats& read_stats() const { return stats_; }

	const PackageIndex* index() const { return index_ ? &*index_ : nullptr; }

	Status read_proxy(CellId id, Proxy& result)
	{
		if (!index_)
			return Status::not_open;
		const auto offset = index_->offset(id);
		if (!offset)
			return Status::missing_cell;
		Proxy proxy;
		const auto status = detail::read_record(file_, *index_, id, *offset, proxy, stats_);
		if (status == Status::ok)
			result = proxy;
		return status;
	}
};

using Reader = BasicReader<std::ifstream>;

// Owns the pair so one file cannot be reopened underneath the other. Opening
// reads only the fixed-size metadata. Proxies verify their samples using WMT
// vertex bytes only. Fine topology and collision data are a separate request.
template <class File>
class BasicPagedReader
{
	fine::BasicReader<File> terrain_;
	BasicReader<File> lod_;
	bool open_ = false;
	friend class PagedWorld;

	Status read_vertex_record(CellId id, fine::Cell& reference)
	{
		return terrain_.read_vertex_record(id, reference);
	}

	Status read_checked_proxy(CellId id, Proxy& proxy, fine::Cell& reference)
	{
		if (!open_)
			return Status::not_open;
		const auto status = lod_.read_proxy(id, proxy);
		if (status != Status::ok)
			return status;
		const auto fine_status = terrain_.read_proxy_reference(id, reference);
		if (fine_status != Status::ok)
			return fine_status;
		return detail::matches_fine(proxy, reference) ? Status::ok : Status::invalid_format;
	}

public:
	template <class Path>
	Status open(const Path& full_path, const Path& proxy_path)
	{
		open_ = false;
		auto status = terrain_.open_paged(full_path);
		if (status == Status::ok)
			status = lod_.open_impl(proxy_path, terrain_, true);
		else
			lod_.open_impl(proxy_path, terrain_, true); // Reset the preceding proxy handle and counters.
		open_ = status == Status::ok;
		return status;
	}

	const PackageIndex* index() const { return open_ ? lod_.index() : nullptr; }
	const fine::ReadStats& terrain_reads() const { return terrain_.read_stats(); }
	const fine::ReadStats& proxy_reads() const { return lod_.read_stats(); }

	Status read_cell(CellId id, fine::Cell& result)
	{
		return open_ ? terrain_.read_cell(id, result) : Status::not_open;
	}

	Status read_proxy(CellId id, Proxy& result)
	{
		Proxy proxy;
		fine::Cell reference;
		const auto status = read_checked_proxy(id, proxy, reference);
		if (status == Status::ok)
			result = proxy;
		return status;
	}
};
}
