#include "../../src/xrEngine/rsg_portable_terrain.h"

#include <cassert>
#include <iostream>
#include <iterator>
#include <map>
#include <vector>

using namespace rsg_streaming::portable_terrain;

static void check_owner(const PackageIndex& index, double x, double z, int cell_x, int cell_z, int triangle)
{
	const auto hit = index.owner(x, z);
	assert(hit && hit->cell.x == cell_x && hit->cell.z == cell_z && hit->index == triangle);
}

int main(int argc, char** argv)
{
	if (argc != 3 || !std::filesystem::create_directory(argv[2]))
	{
		std::cerr << "usage: portable_terrain_test <loners-ohio.wmt> <new scratch directory>\n";
		return 2;
	}
	const auto scratch = std::filesystem::path(argv[2]);
	Reader reader;
	Cell cell{};
	assert(reader.read_cell({0, 0}, cell) == Status::not_open);
	assert(reader.open(argv[1]) == Status::ok);
	const auto& index = *reader.index();
	assert(index.origin_x == -2250 && index.origin_z == -106 && index.cell_count == 8);
	assert(index.first.x == -2 && index.first.z == 0 && index.last.x == 1 && index.last.z == 1);
	assert(!index.offset({-3, 0}) && reader.read_cell({-3, 0}, cell) == Status::missing_cell);

	check_owner(index, -2282, -106, -2, 0, 0);
	check_owner(index, -2250, -90, 0, 1, 0);
	check_owner(index, std::nextafter(-2250., -2251.), -90, -1, 1, 113);
	check_owner(index, -2250, std::nextafter(-90., -91.), 0, 0, 14);
	check_owner(index, -2249, -105, 0, 0, 0);
	check_owner(index, -2248.5, -105, 0, 0, 1);
	check_owner(index, -2248, -104, 0, 0, 18);
	check_owner(index, -2218, -74, 1, 1, 126);
	assert(!index.owner(-2217.5, -74) && !index.owner(-2282, -106.1));
	assert(!index.owner(std::numeric_limits<double>::quiet_NaN(), -90));
	assert(!index.owner(-2250, std::numeric_limits<double>::infinity()));

	std::map<std::pair<int, int>, float> samples;
	int triangles = 0;
	for (int x = 1; x >= -2; --x)
	{
		for (int z = 1; z >= 0; --z)
		{
			assert(index.offset({x, z}) == 32 + 1760 * std::uint64_t(2 * (x + 2) + z));
			assert(reader.read_cell({x, z}, cell) == Status::ok);
			assert(cell.id.x == x && cell.id.z == z && cell.origin_x == -2250 + 16 * x && cell.origin_z == -106 + 16 * z);
			for (const auto& vertex : cell.vertices)
			{
				const auto key = std::make_pair(cell.origin_x + int(vertex.x), cell.origin_z + int(vertex.z));
				const auto sample = samples.emplace(key, vertex.y).first;
				assert(std::memcmp(&sample->second, &vertex.y, sizeof(vertex.y)) == 0);
			}
			triangles += static_cast<int>(cell.triangles.size());
		}
	}
	assert(samples.size() == 561 && triangles == 1024);
	for (int z = -106; z <= -74; z += 2)
	{
		const auto seam = samples.at({-2250, z});
		assert(seam - samples.at({-2252, z}) == samples.at({-2248, z}) - seam);
	}
	std::cout << "pilot cells=8 samples=561 triangles=1024 shared_seam_samples=17\n";

	std::ifstream source(argv[1], std::ios::binary);
	const std::vector<char> original{std::istreambuf_iterator<char>(source), std::istreambuf_iterator<char>()};
	assert(original.size() == 14112);
	const auto reject = [&](const char* name, std::vector<char> bytes, Status expected = Status::invalid_format)
	{
		const auto path = scratch / name;
		{
			std::ofstream output(path, std::ios::binary);
			assert(output.write(bytes.data(), static_cast<std::streamsize>(bytes.size())));
		}
		const auto status = reader.open(path);
		if (status != expected)
			std::cerr << name << " returned " << int(status) << " instead of " << int(expected) << '\n';
		assert(status == expected && !reader.index());
		assert(reader.read_cell({0, 0}, cell) == Status::not_open);
		assert(std::filesystem::remove(path));
	};
	const auto corrupt = [&](const char* name, std::size_t offset, unsigned byte, Status expected = Status::invalid_format)
	{
		auto bytes = original;
		bytes[offset] = static_cast<char>(byte);
		reject(name, std::move(bytes), expected);
	};
	corrupt("magic.wmt", 0, 'X');
	corrupt("version.wmt", 8, 2);
	corrupt("header-size.wmt", 10, 20);
	corrupt("count.wmt", 12, 7);
	corrupt("cell-limit.wmt", 14, 2, Status::cell_limit);
	corrupt("side.wmt", 24, 32);
	corrupt("step.wmt", 26, 1);
	corrupt("record-size.wmt", 29, 0);
	reject("short.wmt", {original.begin(), original.end() - 1});
	auto trailing = original;
	trailing.push_back(0);
	reject("trailing.wmt", std::move(trailing));
	corrupt("duplicate.wmt", 32 + 1760 + 4, 0);
	corrupt("origin-x.wmt", 32 + 8, 0);
	corrupt("origin-y.wmt", 32 + 12, 1);
	corrupt("sample-x.wmt", 32 + 20 + 3, 0x80 | 0x40);
	auto nan_height = original;
	nan_height[32 + 20 + 6] = static_cast<char>(0xc0);
	nan_height[32 + 20 + 7] = 0x7f;
	reject("height-nan.wmt", std::move(nan_height));
	corrupt("index-out-of-range.wmt", 32 + 992, 81);
	auto reversed = original;
	std::swap(reversed[32 + 992 + 2], reversed[32 + 992 + 4]);
	reject("winding.wmt", std::move(reversed));
	corrupt("west-border.wmt", 32 + 1760 * 4 + 24, static_cast<unsigned char>(original[32 + 1760 * 4 + 24]) ^ 1u);
	corrupt("south-border.wmt", 32 + 1760 + 24, static_cast<unsigned char>(original[32 + 1760 + 24]) ^ 1u);
	assert(reader.open(scratch / "missing.wmt") == Status::io_error);

	auto one_cell = std::vector<char>(original.begin(), original.begin() + 32 + 1760);
	one_cell[12] = 1;
	const auto one_cell_path = scratch / "single-cell.wmt";
	{
		std::ofstream output(one_cell_path, std::ios::binary);
		assert(output.write(one_cell.data(), static_cast<std::streamsize>(one_cell.size())));
	}
	assert(reader.open(one_cell_path) == Status::ok);
	check_owner(*reader.index(), -2266, -90, -2, 0, 126);
	assert(!reader.index()->owner(-2250, -90));
	assert(reader.open(argv[1]) == Status::ok);
	assert(std::filesystem::remove(one_cell_path));
	assert(std::filesystem::remove(scratch));
	std::cout << "malformed packages rejected and valid reopen passed\n";
}
