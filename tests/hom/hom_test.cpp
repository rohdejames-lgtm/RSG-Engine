// Checks the engine's occlusion map hierarchy and test against the code they replaced.
// The "old_" functions are the ones from before the SSE2 and coarse-to-fine port.
#include "stdafx.h"
#include "occRasterizer.h"
#include <cstdio>
#include <random>

xrMemory Memory;

static void old_propagade_depth(occD* dest, occD* src, int dim)
{
	for (int y = 0; y < dim; y++)
	{
		for (int x = 0; x < dim; x++)
		{
			occD* base0 = src + (y * 2 + 0) * (dim * 2) + (x * 2);
			occD* base1 = src + (y * 2 + 1) * (dim * 2) + (x * 2);
			occD f = base0[0];
			if (base0[1] > f) f = base0[1];
			if (base1[0] > f) f = base1[0];
			if (base1[1] > f) f = base1[1];
			dest[y * dim + x] = f;
		}
	}
}

static BOOL old_test_Level(occD* depth, int dim, float _x0, float _y0, float _x1, float _y1, occD z)
{
	int x0 = iFloor(_x0 * dim + .5f); clamp(x0, 0, dim - 1);
	int x1 = iFloor(_x1 * dim + .5f); clamp(x1, x0, dim - 1);
	int y0 = iFloor(_y0 * dim + .5f); clamp(y0, 0, dim - 1);
	int y1 = iFloor(_y1 * dim + .5f); clamp(y1, y0, dim - 1);

	for (int y = y0; y <= y1; y++)
	{
		occD* base = depth + y * dim;
		occD* it = base + x0;
		occD* end = base + x1;
		for (; it <= end; it++)
			if (z < *it) return TRUE;
	}
	return FALSE;
}

static BOOL old_test(float x0, float y0, float x1, float y1, float z)
{
	return old_test_Level(Raster.get_depth_level(0), occ_dim_0, x0, y0, x1, y1, Raster.df_2_s32up(z) + 1);
}

static occD old_1[occ_dim_1 * occ_dim_1], old_2[occ_dim_2 * occ_dim_2], old_3[occ_dim_3 * occ_dim_3];

int main()
{
	std::mt19937 rng(12345);
	std::uniform_real_distribution<float> unit(0.f, 1.f);
	std::uniform_real_distribution<float> wide(-0.3f, 1.3f);
	long tests = 0, visible = 0, hidden = 0;

	for (int map = 0; map < 400; ++map)
	{
		// Depth maps of several kinds: noise, large blocks, mostly far, mostly one value
		Raster.clear();
		float* depth = Raster.get_depth();
		const int kind = map % 5;
		const float base = unit(rng);
		for (int i = 0; i < occ_dim * occ_dim; ++i)
		{
			switch (kind)
			{
			case 0: depth[i] = unit(rng) * 4.f - 2.f; break;
			case 1: depth[i] = unit(rng); break;
			case 2: depth[i] = (unit(rng) < 0.02f) ? unit(rng) : 1.f; break;
			case 3: depth[i] = base; break;
			default: break;
			}
		}
		if (kind == 4)
			for (int block = 0; block < 12; ++block)
			{
				const int bx = rng() % occ_dim, by = rng() % occ_dim, bw = 1 + rng() % 30, bh = 1 + rng() % 30;
				const float value = unit(rng);
				for (int y = by; y < by + bh && y < occ_dim; ++y)
					for (int x = bx; x < bx + bw && x < occ_dim; ++x)
						depth[y * occ_dim + x] = value;
			}

		Raster.propagade();

		old_propagade_depth(old_1, Raster.get_depth_level(0), occ_dim_1);
		old_propagade_depth(old_2, old_1, occ_dim_2);
		old_propagade_depth(old_3, old_2, occ_dim_3);
		if (memcmp(old_1, Raster.get_depth_level(1), sizeof(old_1)) ||
			memcmp(old_2, Raster.get_depth_level(2), sizeof(old_2)) ||
			memcmp(old_3, Raster.get_depth_level(3), sizeof(old_3)))
		{
			printf("FAILED: depth levels differ, map %d\n", map);
			return 1;
		}

		for (int i = 0; i < 20000; ++i)
		{
			float x0, y0, x1, y1, z;
			if (i % 4 == 0)
			{
				// small rectangles
				x0 = wide(rng); y0 = wide(rng);
				x1 = x0 + unit(rng) * 0.1f; y1 = y0 + unit(rng) * 0.1f;
			}
			else
			{
				// any rectangle, also inverted and outside the map
				x0 = wide(rng); y0 = wide(rng); x1 = wide(rng); y1 = wide(rng);
			}
			// depths near the values in the map, so both answers occur
			z = (i % 3 == 0) ? depth[rng() % (occ_dim * occ_dim)] + (unit(rng) - .5f) * 1e-6f : unit(rng) * 1.2f - .1f;

			const BOOL expected = old_test(x0, y0, x1, y1, z);
			const BOOL got = Raster.test(x0, y0, x1, y1, z);
			if (expected != got)
			{
				printf("FAILED: map %d rect %f %f %f %f z %f: old %d new %d\n", map, x0, y0, x1, y1, z, expected, got);
				return 1;
			}
			++tests;
			if (got) ++visible; else ++hidden;
		}
	}

	printf("%ld tests, %ld visible, %ld hidden: all the same\n", tests, visible, hidden);
	printf("all passed\n");
	return 0;
}
