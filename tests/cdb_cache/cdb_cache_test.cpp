// Checks the collision tree cache file code (src/xrCDB/cdb_tree_cache.h): a written tree reads
// back identical at another address, and a damaged or foreign file is always refused.
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

typedef uint32_t u32;
#include "cdb_tree_cache.h"

// Same shape as Opcode::AABBNoLeafNode
struct Node
{
	Node() : mData(0), mData2(0) {}
	~Node() {}
	float center[3], extents[3];
	uintptr_t mData;
	uintptr_t mData2;
};

// Like the engine's checksum with SSE4.2: continuing in pieces does not give the checksum of the whole
static u32 test_crc(const void* data, size_t bytes, u32 start)
{
	u32 crc = ~start;
	const unsigned char* p = (const unsigned char*)data;
	for (size_t i = 0; i < bytes; ++i)
	{
		crc ^= p[i];
		for (int bit = 0; bit < 8; ++bit)
			crc = (crc >> 1) ^ (0x82F63B78u & (0u - (crc & 1)));
	}
	return crc;
}

static std::mt19937 rng(2026);

// Same numbering as Opcode's _BuildNoLeafTree: a random complete tree over "count" triangles
static void build(Node* linear, u32 box, u32& current, u32 first, u32 count, const std::vector<u32>& order)
{
	for (int i = 0; i < 3; ++i)
	{
		linear[box].center[i] = float(rng() % 2000) - 1000.f;
		linear[box].extents[i] = float(rng() % 100);
	}
	const u32 left = 1 + rng() % (count - 1), right = count - left;

	if (left == 1)
		linear[box].mData = (uintptr_t(order[first]) << 1) | 1;
	else
	{
		const u32 id = current++;
		linear[box].mData = uintptr_t(&linear[id]);
		build(linear, id, current, first, left, order);
	}

	if (right == 1)
		linear[box].mData2 = (uintptr_t(order[first + left]) << 1) | 1;
	else
	{
		const u32 id = current++;
		linear[box].mData2 = uintptr_t(&linear[id]);
		build(linear, id, current, first + left, right, order);
	}
}

static bool same_link(uintptr_t a, const Node* base_a, uintptr_t b, const Node* base_b)
{
	if ((a & 1) || (b & 1))
		return a == b;
	return ((const Node*)a - base_a) == ((const Node*)b - base_b);
}

static bool same_tree(const Node* a, const Node* b, u32 count)
{
	for (u32 i = 0; i < count; ++i)
	{
		if (memcmp(a[i].center, b[i].center, sizeof(a[i].center)) || memcmp(a[i].extents, b[i].extents, sizeof(a[i].extents)))
			return false;
		if (!same_link(a[i].mData, a, b[i].mData, b) || !same_link(a[i].mData2, a, b[i].mData2, b))
			return false;
	}
	return true;
}

static std::vector<unsigned char> file_bytes(const char* name)
{
	std::vector<unsigned char> bytes;
	FILE* f = fopen(name, "rb");
	int c;
	while ((c = fgetc(f)) != EOF) bytes.push_back((unsigned char)c);
	fclose(f);
	return bytes;
}

static void set_bytes(const char* name, const std::vector<unsigned char>& bytes)
{
	FILE* f = fopen(name, "wb");
	fwrite(bytes.data(), 1, bytes.size(), f);
	fclose(f);
}

// What the engine does: 0 = refused, else the loaded nodes
static Node* load(const char* name, const cdb_tree_cache::header& expected)
{
	FILE* f = fopen(name, "rb");
	if (!f) return 0;
	cdb_tree_cache::header H;
	Node* nodes = 0;
	bool result = cdb_tree_cache::read_header(f, expected, H);
	if (result)
	{
		nodes = (Node*)malloc(sizeof(Node) * expected.nodes_count);
		result = cdb_tree_cache::read_nodes(f, H, nodes, &test_crc);
	}
	fclose(f);
	if (!result) { free(nodes); return 0; }
	return nodes;
}

#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s (round %d)\n", __LINE__, #x, round); return 1; } } while (0)

int main(int argc, char** argv)
{
	const char* name = argv[1];
	long refused = 0;

	for (int round = 0; round < 300; ++round)
	{
		const u32 tris = (round < 4) ? u32(2 + round) : u32(2 + rng() % 3000);
		const u32 verts = tris * 3, count = tris - 1, source_crc = rng();
		std::vector<u32> order(tris);
		for (u32 i = 0; i < tris; ++i) order[i] = i;
		for (u32 i = tris - 1; i > 0; --i) std::swap(order[i], order[rng() % (i + 1)]);

		Node* nodes = (Node*)calloc(count, sizeof(Node));
		u32 current = 1;
		build(nodes, 0, current, 0, tris, order);
		CHECK(current == count);

		const cdb_tree_cache::header H = cdb_tree_cache::make_header<Node>(verts, tris, source_crc, count);
		FILE* f = fopen(name, "wb");
		CHECK(f && cdb_tree_cache::write(f, H, nodes, &test_crc));
		fclose(f);

		// reads back the same tree at another address
		Node* loaded = load(name, H);
		CHECK(loaded && loaded != nodes && same_tree(nodes, loaded, count));
		free(loaded);

		const std::vector<unsigned char> good = file_bytes(name);
		CHECK(good.size() == sizeof(H) + size_t(count) * sizeof(Node));

		// other source data, counts or version: refused
		for (int field = 0; field < 8; ++field)
		{
			cdb_tree_cache::header other = H;
			((u32*)&other)[field] += 1 + rng() % 7;
			if (field == 7) { CHECK(sizeof(H) == 9 * sizeof(u32)); }
			if (field == 7 && other.nodes_count > count) continue; // would read past the test's buffer
			CHECK(!load(name, other)); ++refused;
		}

		// any single damaged byte, a cut or a longer file: refused
		for (int i = 0; i < 40; ++i)
		{
			std::vector<unsigned char> bad = good;
			bad[rng() % bad.size()] ^= (unsigned char)(1u << (rng() % 8));
			set_bytes(name, bad);
			CHECK(!load(name, H)); ++refused;
		}
		{
			std::vector<unsigned char> bad(good.begin(), good.begin() + rng() % good.size());
			set_bytes(name, bad);
			CHECK(!load(name, H)); ++refused;
			bad = good; bad.push_back(0);
			set_bytes(name, bad);
			CHECK(!load(name, H)); ++refused;
		}

		// a wrong link under a correct checksum: refused
		for (int i = 0; i < 12; ++i)
		{
			std::vector<unsigned char> bad = good;
			Node* stored = (Node*)malloc(count * sizeof(Node)); // the nodes in the file are not aligned
			memcpy((void*)stored, bad.data() + sizeof(H), count * sizeof(Node));
			const u32 victim = rng() % count;
			uintptr_t& link = (rng() & 1) ? stored[victim].mData : stored[victim].mData2;
			switch (i % 4)
			{
			case 0: link = uintptr_t(rng() % (victim + 1)) << 1; break; // itself or an earlier node: a loop
			case 1: link = uintptr_t(count + rng() % 5) << 1; break; // past the last node
			case 2: link = (uintptr_t(tris + rng() % 5) << 1) | 1; break; // triangle that does not exist
			default: link = (uintptr_t(1) << 40) | (link & 1); break; // far out of range
			}
			u32 sum = 0;
			for (u32 done = 0; done < count;)
			{
				const u32 part = (count - done < cdb_tree_cache::chunk_nodes) ? count - done : cdb_tree_cache::chunk_nodes;
				sum = test_crc(stored + done, part * sizeof(Node), sum);
				done += part;
			}
			memcpy(bad.data() + sizeof(H), (void*)stored, count * sizeof(Node));
			memcpy(bad.data() + 8 * sizeof(u32), &sum, sizeof(sum));
			free(stored);
			set_bytes(name, bad);
			CHECK(!load(name, H)); ++refused;
		}

		free(nodes);
	}

	printf("300 trees read back identical, %ld damaged or foreign files refused\n", refused);
	printf("all passed\n");
	return 0;
}
