// The game graph: files of versions 10 and 13, version 14, growth beyond 65535 vertices, level.gct.
// Real code: game_graph_space.h, game_graph.h, game_level_cross_table.h, game_graph_builder.cpp.
// With the name of an unpacked chunk 4 of an all.spawn the same is done with it.
#include "engine.h"
#include "game_graph.h"
#include "game_graph_builder.h"
#include <chrono>

std::atomic<u32> g_wide_ids_written{0};
file_system FS;

template <typename T> static void put(std::vector<u8>& out, const T& v) { out.insert(out.end(), (const u8*)&v, (const u8*)&v + sizeof(v)); }
static void put(std::vector<u8>& out, LPCSTR s) { out.insert(out.end(), s, s + strlen(s) + 1); }

struct level_plan { u8 id; u32 vertices; u32 nodes; };

// A graph as the stock tools write it (version 10 or 13)
static std::vector<u8> old_file(u8 version, const std::vector<level_plan>& levels, LPCSTR prefix, u8 guid)
{
	u32 vertices = 0;
	for (const auto& l : levels)
		vertices += l.vertices;
	const u32 edges = vertices * 2, points = vertices; // to the next and the one before; one death point each
	std::vector<u8> out;
	put(out, version); put(out, u16(vertices)); put(out, edges); put(out, points);
	put(out, xrGUID{{guid, guid}});
	put(out, u8(levels.size()));
	for (const auto& l : levels)
	{
		put(out, (std::string(prefix) + std::to_string(l.id)).c_str());
		put(out, Fvector{float(l.id) * 1000, 0, 0}); put(out, l.id); put(out, "section"); put(out, xrGUID{{guid, l.id}});
	}
	u32 i = 0;
	const u32 edge_start = vertices * 42, point_start = edge_start + edges * 6;
	for (const auto& l : levels)
		for (u32 k = 0; k < l.vertices; ++k, ++i)
		{
			GameGraph::SVertex10 v;
			memset((void*)&v, 0, sizeof(v));
			v.tLocalPoint = {float(k), 1, 2}; v.tGlobalPoint = {float(k) + float(l.id) * 1000, 1, 2};
			v.tLevelID = l.id; v.tNodeID = k % l.nodes; v.tVertexTypes[0] = u8(i); v.tVertexTypes[3] = 7;
			v.dwEdgeOffset = edge_start + i * 12; v.dwPointOffset = point_start + i * 20;
			v.tNeighbourCount = 2; v.tDeathPointCount = 1;
			put(out, v);
		}
	for (i = 0; i < vertices; ++i)
	{
		put(out, GameGraph::SEdge10{u16((i + 1) % vertices), float(i)});
		put(out, GameGraph::SEdge10{u16((i + vertices - 1) % vertices), float(i) + .5f});
	}
	for (i = 0; i < vertices; ++i)
	{
		put(out, Fvector{float(i), 0, 0}); put(out, u32(i * 3)); put(out, float(i) * .25f);
	}
	u32 first = 0;
	for (const auto& l : levels)
	{
		put(out, u32(4 + 44 + l.nodes * 6));
		put(out, u32(version)); put(out, l.nodes); put(out, u32(vertices)); put(out, xrGUID{{guid, l.id}}); put(out, xrGUID{{guid, guid}});
		for (u32 k = 0; k < l.nodes; ++k)
			put(out, CGameLevelCrossTable::SCell10{u16(first + k % l.vertices), float(k)});
		first += l.vertices;
	}
	return out;
}

static CGameGraph* open(const std::vector<u8>& file, IReader*& reader)
{
	reader = new IReader(file.data(), int(file.size()));
	return new CGameGraph(*reader);
}

static void check_vertex(const CGameGraph& a, u32 i, const CGameGraph& b, u32 j, const std::vector<u32>* map)
{
	const auto& v = *a.vertex(i);
	const auto& w = *b.vertex(j);
	CHECK(!memcmp(&v.level_point(), &w.level_point(), 12) && v.level_vertex_id() == w.level_vertex_id() && !memcmp(v.vertex_type(), w.vertex_type(), 4));
	CHECK(v.edge_count() == w.edge_count() && v.death_point_count() == w.death_point_count());
	CGameGraph::const_iterator x, xe, y, ye;
	a.begin(i, x, xe);
	b.begin(j, y, ye);
	for (; x != xe; ++x, ++y)
		CHECK((map ? (*map)[x->vertex_id()] : x->vertex_id().value()) == y->vertex_id() && x->distance() == y->distance());
	CGameGraph::const_spawn_iterator p, pe, q, qe;
	a.begin_spawn(i, p, pe);
	b.begin_spawn(j, q, qe);
	CHECK(!memcmp(p, q, (pe - p) * sizeof(*p)));
}

static void check_same(CGameGraph& a, CGameGraph& b)
{
	CHECK(a.header().vertex_count() == b.header().vertex_count() && a.header().edge_count() == b.header().edge_count());
	CHECK(a.header().death_point_count() == b.header().death_point_count() && a.header().guid() == b.header().guid());
	CHECK(a.header().levels().size() == b.header().levels().size());
	for (u32 i = 0; i < a.header().vertex_count(); ++i)
	{
		CHECK(a.vertex(i)->level_id() == b.vertex(i)->level_id() && !memcmp(&a.vertex(i)->game_point(), &b.vertex(i)->game_point(), 12));
		check_vertex(a, i, b, i, nullptr);
	}
	for (const auto& l : a.header().levels())
	{
		a.set_current_level(l.first);
		b.set_current_level(l.first);
		const u32 n = a.cross_table().header().level_vertex_count();
		CHECK(n == b.cross_table().header().level_vertex_count() && a.cross_table().header().level_guid() == b.cross_table().header().level_guid());
		for (u32 i = 0; i < n; ++i)
			CHECK(a.cross_table().vertex(i).game_vertex_id() == b.cross_table().vertex(i).game_vertex_id() && a.cross_table().vertex(i).distance() == b.cross_table().vertex(i).distance());
		CHECK(a.current_level_vertex() == b.current_level_vertex());
	}
}

static void round_trip(const std::vector<u8>& file)
{
	IReader *r, *s;
	CGameGraph* a = open(file, r);
	IWriter w;
	a->save(w);
	CHECK(w.data[0] == XRAI_WIDE_VERSION);
	CGameGraph* b = open(w.data, s);
	check_same(*a, *b);
	IWriter again;
	b->save(again);
	CHECK(again.data == w.data);
	// through the editable copy, unchanged
	void* buffer;
	CGameGraphBuilder builder(*a);
	CGameGraph* c = builder.build(buffer);
	check_same(*a, *c);
	delete c; free(buffer);
	delete b; delete s; delete a; delete r;
}

static void old_test()
{
	const std::vector<level_plan> levels = {{1, 50, 400}, {2, 30, 90}, {9, 7, 7}};
	for (u8 version : {10, 13})
	{
		const std::vector<u8> file = old_file(version, levels, "l", 1);
		round_trip(file);
		IReader* r;
		CGameGraph* g = open(file, r);
		// the values, not only that both ways agree
		CGameGraph::const_iterator e, ee;
		g->begin(60, e, ee);
		CHECK(ee - e == 2 && e[0].vertex_id() == 61 && e[0].distance() == 60.f && e[1].vertex_id() == 59 && e[1].distance() == 60.5f);
		CGameGraph::const_spawn_iterator p, pe;
		g->begin_spawn(60, p, pe);
		CHECK(pe - p == 1 && p->level_vertex_id() == 180 && p->distance() == 15.f);
		CHECK(g->vertex(60)->level_id() == 2 && g->vertex(60)->level_vertex_id() == 10 && g->vertex(60)->vertex_type()[3] == 7);
		g->set_current_level(2);
		CHECK(g->cross_table().vertex(31).game_vertex_id() == 51 && g->cross_table().vertex(31).distance() == 31.f);
		CHECK(!g->valid_vertex_id(87) && g->valid_vertex_id(86) && !g->valid_vertex_id(65535) && !g->valid_vertex_id(u32(-1)));
		delete g; delete r;
	}
	std::vector<u8> file = old_file(10, levels, "l", 1);
	file[0] = 11;
	IReader r(file.data(), int(file.size()));
	CHECK(!CGameGraphBuilder::open_graph(r));
}

// Two graphs of 40000 vertices put together, as the level packs do it
static void growth_test()
{
	const std::vector<u8> base_file = old_file(10, {{1, 39000, 50000}, {2, 1000, 5000}}, "base", 1);
	const std::vector<u8> pack_file = old_file(13, {{3, 30000, 60000}, {4, 10000, 100000}}, "pack", 2);
	IReader *r, *s;
	CGameGraph* base = open(base_file, r);
	CGameGraph* pack = open(pack_file, s);
	CGameGraphBuilder builder(*base);
	std::vector<u32> map;
	string256 reason = "";
	for (u8 level : {3, 4})
		CHECK(builder.append_level(*pack, level, level, Fvector{0, 0, 0}, map, reason));
	u32 no_level = 0, unresolved = 0;
	CHECK(builder.append_edges(*pack, map, 1.f, no_level, unresolved) == 80000 && !no_level && !unresolved);
	void* buffer;
	CGameGraph* g = builder.build(buffer);
	CHECK(g->header().vertex_count() == 80001);
	CHECK(!g->valid_vertex_id(65535) && g->valid_vertex_id(65534) && g->valid_vertex_id(65536) && g->valid_vertex_id(80000) && !g->valid_vertex_id(80001));
	CHECK(g->vertex(65535)->edge_count() == 0 && g->vertex(65535)->level_id() == g->vertex(65534)->level_id());
	for (u32 i = 0; i < 40000; ++i)
	{
		CHECK(map[i] != 65535 && map[i] == 40000 + i + (40000 + i >= 65535));
		check_vertex(*pack, i, *g, map[i], &map);
		check_vertex(*base, i, *g, i, nullptr);
	}
	for (u8 level : {3, 4})
	{
		pack->set_current_level(level);
		g->set_current_level(level);
		for (u32 i = 0; i < pack->cross_table().header().level_vertex_count(); ++i)
		{
			const auto id = g->cross_table().vertex(i).game_vertex_id();
			CHECK(id == map[pack->cross_table().vertex(i).game_vertex_id()] && g->valid_vertex_id(id) && g->vertex(id)->level_id() == level);
			CHECK(g->cross_table().vertex(i).distance() == pack->cross_table().vertex(i).distance());
		}
	}
	u32 vertex; float distance;
	CHECK(g->nearest_vertex(4, Fvector{9000, 1, 2}, vertex, distance) && vertex == map[39000] && distance == 0.f);
	CHECK(g->nearest_vertex(3, Fvector{float(65534 - 40000), 1, 2}, vertex, distance) && vertex == 65534);

	IWriter w;
	g->save(w);
	round_trip(w.data);

	// A pack that has the unused vertex itself
	IReader* t;
	CGameGraph* big = open(w.data, t);
	CGameGraphBuilder second(*base);
	std::vector<u32> map2;
	for (u8 level : {3, 4})
		CHECK(second.append_level(*big, level, level, Fvector{0, 0, 0}, map2, reason));
	CHECK(map2[65535] == u32(-1) && second.vertex_count() == 80001);
	delete big; delete t;

	// level.gct in place of the table in the graph
	std::vector<u8> bare = w.data;
	{
		IReader head(bare.data(), int(bare.size()));
		GameGraph::CHeader h;
		h.load(&head);
		const size_t tables = size_t(head.pos) + size_t(h.vertex_count()) * 44 + size_t(h.edge_count()) * 8 + size_t(h.death_point_count()) * 20;
		size_t at = tables;
		std::vector<u8> rest;
		for (const auto& l : h.levels())
		{
			u32 size;
			memcpy(&size, &bare[at], 4);
			std::vector<u8>& file = FS.files[std::string(*l.second.name()) + "\\level.gct"];
			put(file, u32(0)); put(file, u32(44));
			file.insert(file.end(), &bare[at + 4], &bare[at + 48]);
			put(file, u32(1)); put(file, u32(size - 48));
			file.insert(file.end(), bare.begin() + at + 48, bare.begin() + at + size);
			put(rest, u32(4));
			at += size;
		}
		bare.resize(tables);
		bare.insert(bare.end(), rest.begin(), rest.end());
	}
	CGameGraph* without = open(bare, t);
	check_same(*g, *without);
	{
		CGameGraphBuilder b(*without); // still a graph the packs can be added to
		CHECK(b.level_node_count(1) == 0);
		void* memory;
		CGameGraph* built = b.build(memory);
		check_same(*g, *built);
		delete built; free(memory);
		CGameGraphBuilder c(*base);
		std::vector<u32> map3;
		CHECK(!c.append_level(*without, 3, 3, Fvector{0, 0, 0}, map3, reason) && !strcmp(reason, "no cross table in the pack"));
	}
	FS.files.clear();
	bool refused = false;
	try { without->set_current_level(1); }
	catch (const fatal&) { refused = true; }
	CHECK(refused);
	delete without; delete t;
	delete g; free(buffer);
	delete pack; delete s; delete base; delete r;
}

int main(int argc, char** argv)
{
	try
	{
		old_test();
		growth_test();
		if (argc > 1)
		{
			std::ifstream f(argv[1], std::ios::binary);
			const std::vector<u8> file((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
			CHECK(file.size() > 1000);
			round_trip(file);
			IReader* r;
			const auto t0 = std::chrono::steady_clock::now();
			CGameGraph* g = open(file, r);
			const auto t1 = std::chrono::steady_clock::now();
			printf("%s: %u vertices, %u edges, version %d, round trip through version 14 equal, opened in %.2f ms\n", argv[1], g->header().vertex_count(), g->header().edge_count(),
				g->header().version(), std::chrono::duration<double, std::milli>(t1 - t0).count());
			delete g; delete r;
		}
	}
	catch (const fatal& f) { printf("fatal: %s\n", f.text.c_str()); return 1; }
	puts("graph_test: ok");
}
