#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

namespace rsg_cform_index {
struct RectXZ { double min_x, min_z, max_x, max_z; };
struct Point { double x, y, z; };
struct Triangle { std::array<Point, 3> points; std::uint32_t face_id, metadata; };
enum class Status { ok, invalid_input, io_error, invalid_format, candidate_limit, result_limit };
struct Result { Status status; std::uint64_t candidates; std::vector<Triangle> triangles; };

namespace detail {
inline std::uint32_t u32(const unsigned char* p)
{
    return std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8) |
        (std::uint32_t(p[2]) << 16) | (std::uint32_t(p[3]) << 24);
}
inline std::uint64_t u64(const unsigned char* p)
{
    return u32(p) | (std::uint64_t(u32(p + 4)) << 32);
}
inline float f32(const unsigned char* p)
{
    const auto bits = u32(p);
    float value;
    std::memcpy(&value, &bits, 4);
    return value;
}
inline bool read(std::ifstream& f, std::uint64_t offset, void* dst, std::size_t size)
{
    if (offset > std::uint64_t((std::numeric_limits<std::streamoff>::max)())) return false;
    f.seekg(static_cast<std::streamoff>(offset));
    return bool(f.read(static_cast<char*>(dst), static_cast<std::streamsize>(size)));
}
inline bool length(std::ifstream& f, std::uint64_t& size)
{
    f.seekg(0, std::ios::end);
    const auto pos = f.tellg();
    if (pos < 0) return false;
    size = static_cast<std::uint64_t>(pos);
    return true;
}
inline bool overlaps(double x0, double z0, double x1, double z1, RectXZ rect)
{
    return x0 <= rect.max_x && x1 >= rect.min_x && z0 <= rect.max_z && z1 >= rect.min_z;
}
}

// A mount validates and retains at most max_runs index records. The source is
// opened read-only. Header and length do not establish source identity: callers
// must ensure that this index was created from the exact same CFORM revision.
// The source must remain unchanged for the lifetime of the mount, including its cache.
// The object is not thread-safe; use a separate mount per concurrent reader.
class Index {
    struct Run { std::uint32_t first, count; std::array<float, 6> bounds; };
    struct Cell { std::uint64_t start; std::uint32_t count; };
    std::ifstream source_;
    std::ifstream spatial_file_;
    std::vector<Cell> cells_;
    std::uint32_t width_ = 0, height_ = 0, wide_count_ = 0, cell_size_ = 0;
    std::int32_t origin_x_ = 0, origin_z_ = 0;
    std::uint64_t entries_ = 0, face_list_offset_ = 0, wide_offset_ = 0, max_entries_ = 0;
    bool spatial_ = false;
    std::vector<Run> runs_;
    std::uint32_t vertices_ = 0, face_count_ = 0;
    std::uint64_t faces_offset_ = 0;
    Point translation_{};
    Status status_ = Status::invalid_input;
    static constexpr std::size_t page_bytes = 4092;
    static constexpr std::size_t page_slots = 2048;
    struct Page { std::uint64_t number = (std::numeric_limits<std::uint64_t>::max)(); std::array<unsigned char, page_bytes> bytes{}; };
    std::vector<Page> pages_;

    bool read_vertex(std::uint32_t id, unsigned char* out)
    {
        const std::uint64_t offset = std::uint64_t(id) * 12;
        const auto number = offset / page_bytes;
        auto& page = pages_[number % page_slots];
        if (page.number != number)
        {
            const std::uint64_t start = number * page_bytes;
            const std::uint64_t remaining = std::uint64_t(vertices_) * 12 - start;
            const auto size = static_cast<std::size_t>(remaining < page_bytes ? remaining : page_bytes);
            if (!detail::read(source_, 36 + start, page.bytes.data(), size)) return false;
            page.number = number;
        }
        std::memcpy(out, page.bytes.data() + offset % page_bytes, 12);
        return true;
    }

    Result query_spatial(RectXZ rect, std::uint64_t max_candidates, std::size_t max_results)
    {
        Result result{Status::ok, 0, {}};
        auto fail = [&](Status status) { result.status = status; result.triangles.clear(); source_.clear(); spatial_file_.clear(); return result; };
        std::vector<std::uint32_t> ids;
        const double x0 = std::floor((rect.min_x - translation_.x) / cell_size_) - origin_x_;
        const double x1 = std::floor((rect.max_x - translation_.x) / cell_size_) - origin_x_;
        const double z0 = std::floor((rect.min_z - translation_.z) / cell_size_) - origin_z_;
        const double z1 = std::floor((rect.max_z - translation_.z) / cell_size_) - origin_z_;
        if (x1 >= 0 && z1 >= 0 && x0 < width_ && z0 < height_)
        {
            const auto xmin = static_cast<std::uint32_t>(x0 < 0 ? 0 : x0);
            const auto xmax = static_cast<std::uint32_t>(x1 >= width_ ? width_ - 1 : x1);
            const auto zmin = static_cast<std::uint32_t>(z0 < 0 ? 0 : z0);
            const auto zmax = static_cast<std::uint32_t>(z1 >= height_ ? height_ - 1 : z1);
            for (std::uint32_t z = zmin; z <= zmax; ++z)
                for (std::uint32_t x = xmin; x <= xmax; ++x)
                {
                    const auto cell = cells_[std::uint64_t(z) * width_ + x];
                    if (cell.count > max_entries_ - ids.size()) return fail(Status::candidate_limit);
                    std::vector<unsigned char> bytes(std::size_t(cell.count) * 4);
                    if (!bytes.empty() && !detail::read(spatial_file_, face_list_offset_ + cell.start * 4, bytes.data(), bytes.size())) return fail(Status::io_error);
                    for (std::uint32_t i = 0; i < cell.count; ++i) ids.push_back(detail::u32(bytes.data() + 4 * i));
                }
        }
        for (std::uint32_t i = 0; i < wide_count_; ++i)
        {
            unsigned char bytes[20];
            if (!detail::read(spatial_file_, wide_offset_ + std::uint64_t(i) * 20, bytes, sizeof bytes)) return fail(Status::io_error);
            float b[4]; for (int j=0;j<4;++j) { b[j]=detail::f32(bytes+4+j*4); if (!std::isfinite(b[j])) return fail(Status::invalid_format); }
            if (b[0] > b[2] || b[1] > b[3]) return fail(Status::invalid_format);
            if (detail::overlaps(b[0]+translation_.x,b[1]+translation_.z,b[2]+translation_.x,b[3]+translation_.z,rect))
            { if (ids.size() >= max_entries_) return fail(Status::candidate_limit); ids.push_back(detail::u32(bytes)); }
        }
        std::sort(ids.begin(), ids.end()); ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        result.candidates = ids.size();
        if (ids.size() > max_candidates) return fail(Status::candidate_limit);
        for (auto id : ids)
        {
            if (id >= face_count_) return fail(Status::invalid_format);
            unsigned char face[16];
            if (!detail::read(source_, faces_offset_ + std::uint64_t(id) * 16, face, 16)) return fail(Status::io_error);
            Triangle triangle{}; triangle.face_id = id; triangle.metadata = detail::u32(face + 12);
            double minx = std::numeric_limits<double>::infinity(), minz = minx, maxx = -minx, maxz = -minx;
            for (int j=0;j<3;++j)
            {
                auto v = detail::u32(face + 4*j); if (v >= vertices_) return fail(Status::invalid_format);
                unsigned char b[12]; if (!read_vertex(v,b)) return fail(Status::io_error);
                const float x=detail::f32(b), y=detail::f32(b+4), z=detail::f32(b+8);
                if (!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(z)) return fail(Status::invalid_format);
                Point p{x+translation_.x,y+translation_.y,z+translation_.z}; triangle.points[j]=p;
                if (p.x < minx) minx = p.x;
                if (p.x > maxx) maxx = p.x;
                if (p.z < minz) minz = p.z;
                if (p.z > maxz) maxz = p.z;
            }
            if (detail::overlaps(minx,minz,maxx,maxz,rect))
            { if(result.triangles.size()>=max_results) return fail(Status::result_limit); result.triangles.push_back(triangle); }
        }
        return result;
    }

public:
    std::uint32_t face_count() const noexcept
    {
        return status_ == Status::ok ? face_count_ : 0;
    }

    std::uint32_t vertex_count() const noexcept
    {
        return status_ == Status::ok ? vertices_ : 0;
    }

    // Set the immutable placement of a mounted parent before dispatching queries.
    // Local index bins and the original CFORM remain in the source coordinate space.
    bool set_world_translation(Point translation) noexcept
    {
        if (status_ != Status::ok || !std::isfinite(translation.x) ||
            !std::isfinite(translation.y) || !std::isfinite(translation.z) ||
            std::abs(translation.x) > 65536 || std::abs(translation.y) > 65536 ||
            std::abs(translation.z) > 65536)
            return false;

        translation_ = translation;
        return true;
    }

    Status mount(const std::string& index_path, const std::string& source_path,
        std::uint32_t max_runs = 1000000)
    {
        spatial_ = false;
        spatial_file_.close();
        spatial_file_.clear();
        cells_.clear();
        runs_.clear();
        pages_.clear();
        source_.close();
        source_.clear();
        status_ = Status::invalid_format;
        std::ifstream index(index_path, std::ios::binary);
        source_.open(source_path, std::ios::binary);
        if (!index || !source_) return status_ = Status::io_error;
        std::uint64_t index_size = 0, source_size = 0;
        unsigned char h[48], c[36];
        if (!detail::length(index, index_size) || !detail::length(source_, source_size) ||
            !detail::read(index, 0, h, sizeof h) || !detail::read(source_, 0, c, sizeof c))
            return status_ = Status::io_error;
        const auto version = detail::u32(h + 8);
        const auto vertices = detail::u32(h + 12);
        const auto faces = detail::u32(h + 16);
        const auto batch = detail::u32(h + 20);
        const auto count = detail::u32(h + 24);
        const Point translation{detail::f32(h + 28), detail::f32(h + 32), detail::f32(h + 36)};
        const std::uint64_t offset = 36 + std::uint64_t(vertices) * 12;
        if (std::memcmp(h, "RSGCIX01", 8) || version != 4 || !vertices || !faces || !batch ||
            count > max_runs || batch > 4096 || detail::u32(c) != version || detail::u32(c + 4) != vertices ||
            detail::u32(c + 8) != faces || !std::isfinite(translation.x) ||
            !std::isfinite(translation.y) || !std::isfinite(translation.z) ||
            count != (std::uint64_t(faces) + batch - 1) / batch ||
            index_size != 48 + std::uint64_t(count) * 32 ||
            source_size != offset + std::uint64_t(faces) * 16 || detail::u64(h + 40) != source_size)
            return status_;
        std::vector<Run> parsed;
        parsed.reserve(count);
        for (std::uint32_t i = 0; i < count; ++i)
        {
            unsigned char bytes[32];
            if (!detail::read(index, 48 + std::uint64_t(i) * 32, bytes, sizeof bytes))
                return status_ = Status::io_error;
            Run run{detail::u32(bytes), detail::u32(bytes + 4), {}};
            const std::uint64_t expected = std::uint64_t(i) * batch;
            const auto remaining = std::uint64_t(faces) - expected;
            if (run.first != expected || run.count != (remaining < batch ? remaining : batch)) return status_;
            for (int j = 0; j < 6; ++j)
            {
                run.bounds[j] = detail::f32(bytes + 8 + 4 * j);
                if (!std::isfinite(run.bounds[j])) return status_;
            }
            if (run.bounds[0] > run.bounds[3] || run.bounds[1] > run.bounds[4] ||
                run.bounds[2] > run.bounds[5]) return status_;
            parsed.push_back(run);
        }
        runs_ = std::move(parsed);
        pages_.resize(page_slots);
        vertices_ = vertices;
        faces_offset_ = offset;
        translation_ = translation;
        return status_ = Status::ok;
    }

    // The directory is retained in memory; lists are read on demand. The raw
    // cell-entry budget also limits duplicates before deduplication.
    Status mount_spatial(const std::string& index_path, const std::string& source_path,
        std::uint32_t max_cells = 1000000, std::uint64_t max_entries_per_query = 1000000)
    {
        runs_.clear(); cells_.clear(); pages_.clear(); spatial_ = false;
        source_.close(); source_.clear(); spatial_file_.close(); spatial_file_.clear();
        status_ = Status::invalid_format;
        source_.open(source_path, std::ios::binary);
        spatial_file_.open(index_path, std::ios::binary);
        if (!source_ || !spatial_file_) return status_ = Status::io_error;
        std::uint64_t isize = 0, ssize = 0;
        unsigned char h[72], c[36];
        if (!detail::length(spatial_file_, isize) || !detail::length(source_, ssize) ||
            !detail::read(spatial_file_, 0, h, sizeof h) || !detail::read(source_, 0, c, sizeof c))
            return status_ = Status::io_error;
        const auto version = detail::u32(h + 8), vertices = detail::u32(h + 12), faces = detail::u32(h + 16);
        const auto cell_size = detail::u32(h + 20), width = detail::u32(h + 24), height = detail::u32(h + 28);
        const auto ox = static_cast<std::int32_t>(detail::u32(h + 32));
        const auto oz = static_cast<std::int32_t>(detail::u32(h + 36));
        const Point tr{detail::f32(h + 40), detail::f32(h + 44), detail::f32(h + 48)};
        const auto entries = detail::u64(h + 60);
        const auto wide = detail::u32(h + 68);
        const std::uint64_t n = std::uint64_t(width) * height;
        const std::uint64_t data = 72 + n * 12;
        if (std::memcmp(h, "RSGCIS01", 8) || version != 4 || !vertices || !faces || cell_size != 32 ||
            !width || !height || n > max_cells || entries > (isize / 4) || wide > (isize / 20) ||
            !std::isfinite(tr.x) || !std::isfinite(tr.y) || !std::isfinite(tr.z) ||
            detail::u32(c) != version || detail::u32(c + 4) != vertices || detail::u32(c + 8) != faces ||
            ssize != 36 + std::uint64_t(vertices) * 12 + std::uint64_t(faces) * 16 ||
            detail::u64(h + 52) != ssize || data > isize ||
            entries > (isize - data) / 4 || wide > (isize - data - entries * 4) / 20 ||
            data + entries * 4 + std::uint64_t(wide) * 20 != isize)
            return status_;
        std::vector<Cell> cells; cells.reserve(static_cast<std::size_t>(n));
        for (std::uint64_t i = 0; i < n; ++i)
        {
            unsigned char row[12];
            if (!detail::read(spatial_file_, 72 + i * 12, row, sizeof row)) return status_ = Status::io_error;
            Cell cell{detail::u64(row), detail::u32(row + 8)};
            if (cell.start > entries || cell.count > entries - cell.start) return status_;
            cells.push_back(cell);
        }
        cells_ = std::move(cells); pages_.resize(page_slots); vertices_ = vertices; face_count_ = faces;
        faces_offset_ = 36 + std::uint64_t(vertices) * 12; translation_ = tr;
        width_ = width; height_ = height; cell_size_ = cell_size; origin_x_ = ox; origin_z_ = oz;
        entries_ = entries; face_list_offset_ = data; wide_offset_ = data + entries * 4;
        wide_count_ = wide; max_entries_ = max_entries_per_query; spatial_ = true;
        return status_ = Status::ok;
    }

    Result query(RectXZ rect, std::uint64_t max_candidates, std::size_t max_results)
    {
        Result result{status_, 0, {}};
        if (status_ != Status::ok) return result;
        if (!std::isfinite(rect.min_x) || !std::isfinite(rect.min_z) ||
            !std::isfinite(rect.max_x) || !std::isfinite(rect.max_z) ||
            rect.min_x > rect.max_x || rect.min_z > rect.max_z)
        {
            result.status = Status::invalid_input;
            return result;
        }
        auto fail = [&](Status status) {
            result.status = status;
            result.triangles.clear();
            source_.clear();
            return result;
        };
        if (spatial_) return query_spatial(rect, max_candidates, max_results);
        for (const auto& run : runs_)
        {
            const auto& b = run.bounds;
            if (!detail::overlaps(b[0] + translation_.x, b[2] + translation_.z,
                b[3] + translation_.x, b[5] + translation_.z, rect)) continue;
            if (run.count > max_candidates - result.candidates) return fail(Status::candidate_limit);
            result.candidates += run.count;
            std::vector<unsigned char> faces(std::size_t(run.count) * 16);
            if (!detail::read(source_, faces_offset_ + std::uint64_t(run.first) * 16, faces.data(), faces.size()))
                return fail(Status::io_error);
            for (std::uint32_t i = 0; i < run.count; ++i)
            {
                const auto* face = faces.data() + std::size_t(i) * 16;
                Triangle triangle{};
                triangle.face_id = run.first + i;
                triangle.metadata = detail::u32(face + 12);
                double min_x = std::numeric_limits<double>::infinity(), min_z = min_x;
                double max_x = -min_x, max_z = -min_x;
                for (int j = 0; j < 3; ++j)
                {
                    const auto id = detail::u32(face + 4 * j);
                    if (id >= vertices_) return fail(Status::invalid_format);
                    unsigned char bytes[12];
                    if (!read_vertex(id, bytes)) return fail(Status::io_error);
                    const float x = detail::f32(bytes), y = detail::f32(bytes + 4), z = detail::f32(bytes + 8);
                    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return fail(Status::invalid_format);
                    const Point p{x + translation_.x, y + translation_.y, z + translation_.z};
                    triangle.points[j] = p;
                    if (p.x < min_x) min_x = p.x;
                    if (p.x > max_x) max_x = p.x;
                    if (p.z < min_z) min_z = p.z;
                    if (p.z > max_z) max_z = p.z;
                }
                if (detail::overlaps(min_x, min_z, max_x, max_z, rect))
                {
                    if (result.triangles.size() >= max_results) return fail(Status::result_limit);
                    result.triangles.push_back(triangle);
                }
            }
        }
        return result;
    }
};
}
