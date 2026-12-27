#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <random>
#include <vector>
#define dSINGLE
typedef float dReal;
#include "fastdot.inc"
#include "rows8.inc"

static std::mt19937 rng(20261226);
static float number(int kind)
{
	const float u = float(rng()) / 4294967296.f * 2.f - 1.f;
	switch (kind)
	{
	case 0: return u;
	case 1: return u * std::pow(10.f, float(int(rng() % 60) - 30)); // far apart: every addition rounds
	case 2: return rng() % 4 ? u : 0.f;
	case 3: return (rng() % 7 == 0 ? -0.f : rng() % 5 == 0 ? std::numeric_limits<float>::denorm_min() * float(rng() % 1000) : u);
	default: return rng() % 50 == 0 ? (rng() % 2 ? 1e30f : -1e30f) : u * 1e10f; // some sums overflow to infinity
	}
}

int main()
{
#ifndef dROWS8
	puts("solver_rows8: not built for this processor, dDot is used");
	return 0;
#else
	unsigned long long sums = 0;
	for (int round = 0; round < 40000; ++round)
	{
		const int n = round < 2000 ? round % 201 : int(rng() % 201), count = round < 400 ? round % 40 : int(rng() % 201);
		const int kind = round % 5, skip = n + int(rng() % 4);
		std::vector<float> a(size_t(count) * (skip ? skip : 1) + 1), q(n + 1), fast(count + 1, 7.f), old(count + 1, 7.f);
		std::vector<float*> rows(count + 1);
		for (auto& v : a) v = number(kind);
		for (auto& v : q) v = number(kind);
		// the rows of the solver are pointers and not in order
		for (int i = 0; i < count; ++i) rows[i] = a.data() + size_t(rng() % (count ? count : 1)) * skip;
		for (int mode = 1; mode <= 2; ++mode)
		{
			dSetLCPRows8(mode);
			dDotRows(rows.data(), q.data(), n, count, fast.data());
			for (int i = 0; i < count; ++i) old[i] = dDot(rows[i], q.data(), n);
			if (memcmp(fast.data(), old.data(), sizeof(float) * (count + 1)))
			{
				printf("FAILED: %d rows of %d numbers (kind %d, mode %d) do not have the bits of dDot\n", count, n, kind, mode);
				return 1;
			}
		}
		if (dGetLCPRows8Differences())
		{
			printf("FAILED: mode 2 counted %ld differences\n", dGetLCPRows8Differences());
			return 1;
		}
		sums += count;
	}
	printf("solver_rows8: %llu sums with the same bits as dDot\n", sums);

	// the time; each way on numbers of its own
	for (int n : {3, 6, 12, 24, 48, 100, 200})
	{
		const int count = n; // as many rows outside as inside, as in the middle of a solve
		double time[2] = {0, 0};
		float keep = 0;
		for (int turn = 0; turn < 6; ++turn)
		{
			dSetLCPRows8(turn & 1);
			std::vector<float> a(size_t(count) * n), q(n), p(count);
			std::vector<float*> rows(count);
			for (int i = 0; i < count; ++i) rows[i] = a.data() + size_t(i) * n;
			for (int round = 0; round < 2000000 / (n * count + 50); ++round)
			{
				if (round % 16 == 0) { for (auto& v : a) v = number(0); for (auto& v : q) v = number(0); }
				const auto t0 = std::chrono::steady_clock::now();
				dDotRows(rows.data(), q.data(), n, count, p.data());
				time[turn & 1] += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
				keep += p[count / 2];
			}
		}
		printf("  %3d rows of %3d numbers: dDot %7.0f us, eight rows side by side %7.0f us (%.2f times)%s\n", count, n, time[0], time[1], time[0] / time[1], keep == 12345.f ? "!" : "");
	}
	return 0;
#endif
}
