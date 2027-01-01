// A cooked world through the engine's own reader, world_format.h: index, every page, ground collision, objects, models.
// Built and run by test_objects.py. Nonzero exit and a line on the first fault.
#include "world_format.h"
#include <cstdio>
#include <cstdlib>
namespace wf = world_format;
extern "C" std::size_t cook_decompress(void* to, std::size_t to_size, const char* from, std::size_t from_size);

static std::size_t unpack(void* to, std::size_t to_size, const void* from, std::size_t from_size)
{
	return cook_decompress(to, to_size, static_cast<const char*>(from), from_size);
}

static void need(bool ok, const std::string& text)
{
	if (ok)
		return;
	std::printf("FAIL %s\n", text.c_str());
	std::exit(1);
}

int main(int, char** arguments)
{
	wf::Index index;
	std::string error;
	need(index.open(arguments[1], error), error);
	const auto& h = index.header;
	wf::Reader reader(index);
	std::vector<std::uint16_t> materials(index.materials.size());
	std::size_t pages = 0, far_instances = 0, instances = 0, nodes = 0;
	for (std::uint32_t k = 0; k < index.pages.size(); ++k)
	{
		const auto x = h.min_x + std::int32_t(k % h.pages_x), z = h.min_z + std::int32_t(k / h.pages_x);
		wf::Page page;
		std::vector<wf::Instance> a;
		std::vector<wf::CollisionNode> tree;
		std::vector<wf::Vertex> ground;
		need(reader.read(x, z, true, page, error) && page.section(wf::Kind::instances, 0, unpack, a, error) &&
			page.section(wf::Kind::terrain_vb, h.lod_count - 1, unpack, ground, error), error);
		far_instances += a.size();
		wf::Collision solid;
		need(reader.read(x, z, false, page, error) && page.section(wf::Kind::instances, 0, unpack, a, error) &&
			page.section(static_cast<wf::Kind>(32), 0, unpack, tree, error) &&
			wf::hydrate_collision(index, page, unpack, materials.data(), 0, solid, error), error);
		instances += a.size();
		nodes += tree.size();
		++pages;
	}
	need(far_instances == instances, "the far part of a page lacks instances");
	// The models: pages of the last pack, numbered by asset, z = INT32_MIN. Names are all the tables this reader knows of them.
	std::size_t models = 0;
	for (const auto c : index.assets)
		models += !c;
	std::printf("reader: pages=%zu instances=%zu instance_nodes=%zu model_names=%zu result=PASS\n", pages, instances, nodes, models);
}
