// See run.sh
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <vector>
#include "cut.inc"

#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

// the loop of the solver
static void shuffle(std::vector<int>& order, QuickRandom& random)
{
	const int m = int(order.size());
	for (int k = m - 1; k > 0; --k)
	{
		const int swapk = int(random.below(unsigned(k) + 1));
		const int tmp = order[k];
		order[k] = order[swapk];
		order[swapk] = tmp;
	}
}

int main()
{
	QuickRandom random;
	CHECK(random.state != 0);
	for (unsigned seed : {1u, 2u, 0x9E3779B9u, 0xFFFFFFFFu, 12345u})
	{
		random.state = seed;
		// in range, and every number comes
		for (unsigned n : {1u, 2u, 3u, 7u, 64u, 1000u})
		{
			std::vector<unsigned> count(n, 0);
			for (unsigned i = 0; i < n * 400; ++i)
			{
				const unsigned x = random.below(n);
				CHECK(x < n);
				++count[x];
			}
			for (unsigned c : count)
				CHECK(c > 200 && c < 600);
		}
		CHECK(random.state != 0);

		// every order of four rows about equally often: 24 orders, 10000 of each expected
		std::map<std::vector<int>, int> seen;
		for (int i = 0; i < 240000; ++i)
		{
			std::vector<int> order = {0, 1, 2, 3};
			shuffle(order, random);
			++seen[order];
		}
		CHECK(seen.size() == 24);
		for (const auto& s : seen)
			CHECK(s.second > 9000 && s.second < 11000);

		// a shuffle keeps every row, of any size
		for (int m : {0, 1, 2, 5, 333})
		{
			std::vector<int> order(m);
			for (int i = 0; i < m; ++i)
				order[i] = i;
			shuffle(order, random);
			std::vector<bool> there(m, false);
			for (int row : order)
			{
				CHECK(row >= 0 && row < m && !there[row]);
				there[row] = true;
			}
		}
		// a row of a long list lands everywhere
		std::vector<int> place(50, 0);
		for (int i = 0; i < 50000; ++i)
		{
			std::vector<int> order(50);
			for (int j = 0; j < 50; ++j)
				order[j] = j;
			shuffle(order, random);
			for (int j = 0; j < 50; ++j)
				if (order[j] == 0)
					++place[j];
		}
		for (int c : place)
			CHECK(c > 800 && c < 1200);
	}
	printf("quick_shuffle: ok\n");
	return 0;
}
