#include "vertex_grid.h"
#include <chrono>
#include <cstdio>
#include <limits>
#include <random>

struct point { float x, y, z; };

// Collector::VPack with Fvector::similar
static unsigned old_pack(std::vector<point>& verts, const point& V, float eps)
{
	for (size_t i = 0; i < verts.size(); ++i)
		if (std::fabs(verts[i].x - V.x) < eps && std::fabs(verts[i].y - V.y) < eps && std::fabs(verts[i].z - V.z) < eps)
			return unsigned(i);
	verts.push_back(V);
	return unsigned(verts.size() - 1);
}

static unsigned new_pack(CDB::vertex_grid<point>& grid, std::vector<point>& verts, const point& V)
{
	const unsigned found = grid.find(verts, V);
	if (found == verts.size())
	{
		verts.push_back(V);
		grid.added(verts);
	}
	return found;
}

static size_t checks = 0;

static bool compare(const char* name, const std::vector<point>& input, float eps)
{
	std::vector<point> a, b;
	CDB::vertex_grid<point> grid(eps);
	for (const point& p : input)
	{
		const unsigned x = old_pack(a, p, eps), y = new_pack(grid, b, p);
		++checks;
		if (x != y || a.size() != b.size())
		{
			std::printf("FAIL %s: %u, expected %u, point %.9g %.9g %.9g\n", name, y, x, p.x, p.y, p.z);
			return false;
		}
	}
	return true;
}

int main()
{
	std::mt19937 random(7);
	const auto in = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(random); };
	bool good = true;
	for (float eps : {0.01f, 0.00001f, 0.5f})
	{
		for (float base : {0.f, 700.f, -2500.f, 100000.f})
		{
			// Crowded: many candidates within eps, so that the first of them matters
			std::vector<point> p;
			for (int i = 0; i < 4000; ++i)
				p.push_back({base + in(-8, 8) * eps, base + in(-8, 8) * eps, base + in(-8, 8) * eps});
			good &= compare("crowded", p, eps);
			// Corners of triangles on a raster, moved by about eps; borders of cells included
			p.clear();
			for (int i = 0; i < 6000; ++i)
			{
				const float step = eps * 16;
				p.push_back({base + std::floor(in(0, 12)) * step + std::floor(in(-2, 3)) * eps,
				             base + std::floor(in(0, 12)) * step + std::floor(in(-2, 3)) * eps * 0.5f,
				             base + std::floor(in(0, 12)) * step});
			}
			good &= compare("raster", p, eps);
			// Neighbours of the limit in the last digit
			p.clear();
			for (int i = 0; i < 1500; ++i)
			{
				const point a = {base + in(-50, 50), base + in(-50, 50), base + in(-50, 50)};
				p.push_back(a);
				for (int j = -2; j <= 2; ++j)
				{
					float x = a.x + eps;
					for (int k = 0; k < std::abs(j); ++k)
						x = std::nextafter(x, j < 0 ? -1e9f : 1e9f);
					p.push_back({x, a.y, a.z});
				}
			}
			good &= compare("limit", p, eps);
		}
	}
	const float inf = std::numeric_limits<float>::infinity(), nan = std::numeric_limits<float>::quiet_NaN();
	std::vector<point> odd;
	for (int i = 0; i < 3000; ++i)
	{
		const float values[] = {0, -0.f, 1, inf, -inf, nan, 3e38f, -3e38f, 1e-40f, 1.005f};
		odd.push_back({values[random() % 10], values[random() % 10], values[random() % 10]});
	}
	good &= compare("odd numbers", odd, 0.01f);
	if (!good)
		return 1;
	std::printf("same index for %zu points\n", checks);

	for (int triangles : {10000, 30000})
	{
		std::vector<point> p;
		for (int i = 0; i < triangles * 3; ++i)
			p.push_back({std::floor(in(0, 1000)), std::floor(in(0, 5)), std::floor(in(0, float(triangles) / 5000))});
		const auto t0 = std::chrono::steady_clock::now();
		std::vector<point> a, b;
		size_t sum = 0;
		for (const point& q : p) sum += old_pack(a, q, 0.01f);
		const auto t1 = std::chrono::steady_clock::now();
		CDB::vertex_grid<point> grid(0.01f);
		for (const point& q : p) sum -= new_pack(grid, b, q);
		const auto t2 = std::chrono::steady_clock::now();
		std::printf("%d triangles, %zu vertices: all %.1f ms, grid %.1f ms%s\n", triangles, a.size(),
			std::chrono::duration<double, std::milli>(t1 - t0).count(),
			std::chrono::duration<double, std::milli>(t2 - t1).count(), sum ? ", DIFFERENT" : "");
		if (sum)
			return 1;
	}
	return 0;
}
