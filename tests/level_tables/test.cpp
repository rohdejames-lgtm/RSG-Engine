// A base graph and two packs joined by CGameGraphBuilder: the table every level gets by set_current_level and the whole
// saved graph go to a file. run.sh makes this program with the builder of today and with the one before and compares the files.
#include "stdafx.h"
#include "game_graph_builder.h"

static u32 seed = 7;
static u32 rnd(u32 n) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) % n; }

struct Level { u8 id; const char* name; u32 points, nodes; u64 guid; u32 version; };

static std::vector<u8> make(const std::vector<Level>& levels, u32 version, u64 game_guid, size_t* first_cells = nullptr)
{
	IWriter w;
	u32 total = 0;
	for (auto& l : levels) total += l.points;
	const bool wide = version == 14;
	w.w_u8(u8(version));
	if (wide) w.w_u32(total); else { u16 v = u16(total); w.w(&v, 2); }
	w.w_u32(total); // one edge per vertex, to the next one
	w.w_u32(total); // one death point per vertex
	u64 g[2] = {game_guid, 1}; w.w(g, 16);
	w.w_u8(u8(levels.size()));
	for (auto& l : levels)
	{
		w.w_stringZ({l.name}); w.w_fvector3({float(l.id), 0, 0}); w.w_u8(l.id); w.w_stringZ({l.name});
		u64 h[2] = {l.guid, 2}; w.w(h, 16);
	}
	const u32 vs = wide ? 44 : 42, es = wide ? 8 : 6;
	u32 i = 0;
	for (auto& l : levels) for (u32 k = 0; k < l.points; ++k, ++i)
	{
		Fvector p{float(rnd(1000)), 0, float(rnd(1000))}; w.w(&p, 12); w.w(&p, 12);
		u8 types[4] = {u8(k), 1, 2, 3}, tail[4] = {l.id, 1, 1, 0};
		if (wide) { u32 v[3] = {k, i, i}; w.w(v, 12); w.w(types, 4); w.w(tail, 4); }
		else { u32 v = u32(l.id) | k << 8; w.w(&v, 4); w.w(types, 4); u32 o[2] = {total * vs + i * es, total * (vs + es) + i * 20}; w.w(o, 8); w.w(tail + 1, 2); }
	}
	for (i = 0; i < total; ++i) { u32 to = (i + 1) % total; w.w(&to, wide ? 4 : 2); float d = float(rnd(50)); w.w(&d, 4); }
	for (i = 0; i < total; ++i) { float d[5] = {float(i), 1, 2, 3, 4}; w.w(d, 20); }
	u32 start = 0;
	for (auto& l : levels)
	{
		if (!l.nodes) w.w_u32(4);
		else
		{
			const u32 cs = l.version == 14 ? 8 : 6;
			w.w_u32(4 + 44 + l.nodes * cs);
			u32 h[3] = {l.version, l.nodes, l.points}; w.w(h, 12);
			u64 a[2] = {l.guid, 2}; w.w(a, 16); w.w(g, 16);
			if (first_cells) { *first_cells = w.data.size(); first_cells = nullptr; }
			// distances are any 32 bits, also ones that are no number
			for (u32 n = 0; n < l.nodes; ++n) { u32 to = start + rnd(l.points); w.w(&to, cs - 4); u32 d = rnd(1 << 24) << 8 | rnd(256); w.w(&d, 4); }
		}
		start += l.points;
	}
	return w.data;
}

struct Pack
{
	std::vector<u8> bytes;
	CGameGraph* graph;
	xr_vector<u32> map;
#ifndef BEFORE
	LEVEL_PACK_FILE file;
#endif
	Pack(std::vector<u8> b, LPCSTR name, int* closed) : bytes(std::move(b)) { open(name, closed); }
	void open(LPCSTR name, int* closed)
	{
		auto* chunk = new IReader(bytes.data(), bytes.size());
		graph = CGameGraphBuilder::open_graph(*chunk);
		map.assign(graph->header().vertex_count(), u32(-1));
#ifndef BEFORE
		auto* whole = new IReader(bytes.data(), bytes.size());
		chunk->closed = whole->closed = closed;
		file = std::make_shared<SLevelPackFile>(name, whole, chunk);
#else
		(void)name; (void)closed; delete chunk;
#endif
	}
	void close()
	{
		delete graph;
#ifndef BEFORE
		file.reset();
#endif
	}
};
#ifndef BEFORE
#define PACK(p) *p.graph, p.file
#else
#define PACK(p) *p.graph
#endif

int main(int, char** argv)
{
	FILE* out = fopen(argv[1], "wb");
	const auto text = [&](const char* s) { fwrite(s, 1, strlen(s) + 1, out); };
	int closed = 0;
#ifndef BEFORE
	psPackTableInFile = atoi(argv[2]);
#endif

	const auto base_bytes = make({{1, "a", 40, 1000, 11, 10}, {2, "b", 30, 200000, 12, 13}, {5, "c", 10, 0, 13, 10}, {9, "d", 20, 3000, 14, 14}}, 10, 77);
	size_t cells = 0;
	Pack one(make({{1, "x", 50, 700001, 21, 10}, {2, "b", 45, 131072, 22, 13}, {3, "unused", 5, 9, 23, 10}}, 13, 88), "one", &closed);
	Pack two(make({{4, "y", 60, 262145, 31, 14}, {6, "z", 300, 5, 32, 10}}, 14, 99, &cells), "two", &closed);

	IReader stream(base_bytes.data(), base_bytes.size());
	auto* base = new CGameGraph(stream);
	void* buffer = nullptr;
	CGameGraph* graph;
	string256 reason = "";
	{
		CGameGraphBuilder builder(*base);
		GameGraph::_LEVEL_ID id;
		u32 a, b, c;
		check(builder.append_level(PACK(one), 1, 7, {1, 2, 3}, one.map, reason), "append", reason);
		check(builder.substitute_level(PACK(one), 2, one.map, id, a, b, c, reason) && id == 2, "substitute", reason);
		check(builder.append_level(PACK(two), 4, 3, {0, 0, 0}, two.map, reason), "append", reason);
		check(builder.append_level(PACK(two), 6, 200, {0, 0, 0}, two.map, reason), "append", reason);
		check(!builder.append_level(PACK(two), 6, 200, {0, 0, 0}, two.map, reason), "append twice", "");
		text(reason);
		builder.append_edges(*one.graph, one.map, 1000.f, a, b);
		graph = builder.build(buffer);
	}
	delete base;
	one.close();
	two.close();
	check(closed == 0, "a pack file was closed too early", "");

	for (int round = 0; round < 2; ++round)
		for (u32 level : {7u, 1u, 2u, 3u, 9u, 200u, 7u})
		{
			graph->set_current_level(level);
			const auto& table = graph->cross_table();
			fwrite(&table.header(), 1, sizeof(table.header()), out);
			for (u32 i = 0; i < table.header().level_vertex_count(); ++i) { const auto cell = table.vertex(i); fwrite(&cell, 1, sizeof(cell), out); }
			const u32 some = graph->current_level_vertex();
			fwrite(&some, 1, 4, out);
		}
	IWriter saved;
	graph->save(saved);
	fwrite(saved.data.data(), 1, saved.data.size(), out);
	delete graph;
	xr_free(buffer);
#ifndef BEFORE
	check(closed == 4, "a pack file stayed open", "");
	// In each round 7 is set twice, 2, 3 and 200 once: with 0 each is a new table, and saving always writes four
	check(raw_blocks == (psPackTableInFile ? 4 : 2 * 5 + 4), "the wrong number of tables was copied", "");
#endif

	// Bad cells: the lowest one is named. Then a table that passed is trusted while the file is the same, and only then
	const auto open_and_append = [&](u32 age)
	{
		FS.test_age = age;
		two.open("two", nullptr);
		IReader again(base_bytes.data(), base_bytes.size());
		CGameGraph fresh(again);
		CGameGraphBuilder builder(fresh);
		const bool ok = builder.append_level(PACK(two), 4, 3, {0, 0, 0}, two.map, reason);
		two.close();
		return ok;
	};
	for (u32 bad : {262144u, 200000u, 131072u, 131071u, 3u})
	{
		const u32 to = bad % 2 ? 100 : 5000; // another level of the pack, no vertex at all
		memcpy(&two.bytes[cells + bad * 8], &to, 4);
		check(!open_and_append(100 + bad), "bad cell not found", "");
		text(reason);
	}
#ifndef BEFORE
	check(open_and_append(1), "a checked table is walked again", reason);
	check(!open_and_append(2), "a changed file is trusted", "");
#endif
	fclose(out);
}
