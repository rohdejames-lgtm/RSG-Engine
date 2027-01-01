// Test of the node memory of CLevelGraph (AI map of the paged world, step 1). It reads level.ai once more into the packed
// nodes of 25 bytes that the engine used up to 2.0.84 and asks both the same questions: the old code stands below.
//
// Asked for with -rsg_ai_nodes on the command line, or with RSG_AI_NODES=1 in the environment (run-test.ps1 hands that
// on to the game). It runs at the end of each load of an AI map and writes one line: [AI-NODES] PASS or [AI-NODES] FAIL.
// A planted fault has to fail: -rsg_ai_nodes N or RSG_AI_NODES=N, with N
//   2: each 997th node loses a link    3: each 997th node lies a little higher    4: two slots are exchanged
//
// Step 2, the search memory: the old paths are searched in the old memory too (one entry a node, 26 bits for its number).
// A second line, [AI-SEARCH] PASS or [AI-SEARCH] FAIL, is about the same 1,000 paths searched by the 8 workers of
// mt_paths 8, with and without closed nodes, and about the memory of a worker. Its planted faults:
//   5: the workers have one search tile only (a level of one page does not notice)    6: closed nodes are not opened again
//   7: numbers of nodes are cut to 26 bits
// A paged world has no level.ai to compare with. There each page is looked at when it comes in, also when it comes again:
// a line [AI-NODES] PAGE PASS or FAIL. Its planted fault, 8: one node has the number of the next cell
// And for each neighbour page that is there a path is searched from the one to the other, with the search memory of the
// level: a line [AI-NODES] EDGE PASS or FAIL. Its planted fault, 9: a search memory of one page
// 10 is planted in the pager (WorldPager::needs_ai): nobody waits for the AI nodes of ground that came before the level graph
#include "stdafx.h"
#include "level_graph_check.h"
#include "level_graph.h"
#include "ai_space.h"
#include "graph_engine.h"
#include "path_batch.h"
#include "cover_manager.h"
#include "cover_point.h"
#include <atomic>

extern int g_ai_vertex_search;

namespace
{
	struct COldVertex : public NodeCompressed13
	{
		ICF const NodePosition13& position() const { return p; }
	};
	static_assert(sizeof(COldVertex) == 25, "The old node has 25 bytes");

	struct CCheckRandom
	{
		u32 state;
		explicit CCheckRandom(u32 seed) : state(seed * 2654435761u + 12345u) { if (!state) state = 1; }
		u32 next()
		{
			state ^= state << 13;
			state ^= state >> 17;
			state ^= state << 5;
			return state;
		}
		u32 below(u32 n) { return u32((u64(next()) * n) >> 32); }
		float between(float a, float b) { return a + (b - a) * (float(next() >> 8) / 16777216.f); }
	};

	// A list of ids in its order, as one number
	struct CListHash
	{
		u64 value = 14695981039346656037ull;
		u32 count = 0;
		void add(u32 id) { value = (value ^ id) * 1099511628211ull; ++count; }
		bool operator!=(const CListHash& other) const { return value != other.value || count != other.count; }
	};
}

class COldGraph;
class COldEngine;

typedef SBaseParameters<GraphEngineSpace::_dist_type, GraphEngineSpace::_index_type, GraphEngineSpace::_iteration_type> CCheckParameters;

// One of the 1,000 paths: from, to, and what the old code finds
struct CCheckWay
{
	u32 start, goal;
	bool found, found_closed;
	xr_vector<u32> path, path_closed; // without closed nodes, and with these closed:
	xr_vector<u32> closed;
};

class CLevelGraphCheck
{
public:
	static void page(CLevelGraph& graph, u32 entry);
	static void page_edge(const CLevelGraph& graph, u32 from, int side);

	static int fault()
	{
		static const int number = []()
		{
			if (const char* const found = strstr(Core.Params, "-rsg_ai_nodes"))
				return _max(atoi(found + xr_strlen("-rsg_ai_nodes")), 1);
			char text[16] = {};
			const DWORD length = GetEnvironmentVariableA("RSG_AI_NODES", text, sizeof(text));
			return (length && length < sizeof(text)) ? atoi(text) : 0;
		}();
		return number;
	}

	// An old node in the form that the geometry functions of CLevelGraph take; those did not change
	static CLevelGraph::CVertex view(const COldVertex& from)
	{
		CLevelGraph::CVertex to;
		for (u8 k = 0; k < 4; ++k)
			to.m_link[k] = from.link(k);
		to.m_high = from.high;
		to.m_low = from.low;
		to.m_plane = from.plane;
		to.m_position = from.p;
		return to;
	}

	static void plant(CLevelGraph& graph, bool take_out);
	static void run(CLevelGraph& graph, LPCSTR level_name);
	static u32 compare_nodes(const CLevelGraph& graph, const COldGraph& old);
	static u32 compare_no_nodes(const CLevelGraph& graph);
	static u32 compare_numbers();
	static u32 compare_few_tiles(const CLevelGraph& graph, const xr_vector<CCheckWay>& ways, const CCheckParameters& parameters);
	static void run_search(CLevelGraph& graph, COldGraph& old, COldEngine& old_engine, xr_vector<CCheckWay>& ways,
	                       const CCheckParameters& parameters, LPCSTR level_name);
};

// CLevelGraph as it was in 2.0.84, as far as its answers hang on the array of nodes
class COldGraph
{
public:
	typedef COldVertex CVertex;
	typedef u32 const_iterator;
	enum
	{
		large_visited_node_count = CLevelGraph::large_visited_node_count,
		goal_check_node_count = CLevelGraph::goal_check_node_count
	};

	const CLevelGraph& now; // for what hangs on the head of the file and on one node only
	COldVertex* nodes;
	u32 count, row, sorted;
	xr_vector<bool> mask;

	explicit COldGraph(const CLevelGraph& graph) : now(graph), nodes(nullptr), count(0), row(graph.row_length()), sorted(0)
	{
		string_path name;
		FS.update_path(name, "$level$", "level.ai");
		IReader* file = FS.r_open(name);
		R_ASSERT2(file, "Cannot open level.ai");
		const hdrNODES head = *(const hdrNODES*)file->pointer();
		file->advance(sizeof(hdrNODES));
		count = head.count;
		nodes = (COldVertex*)VirtualAlloc(nullptr, size_t(count) * sizeof(COldVertex) + 16, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
		R_ASSERT2(nodes, "No memory for the test of the AI nodes");
		if (head.version == XRAI_LARGE_VERSION)
			CopyMemory(nodes, file->pointer(), size_t(count) * sizeof(COldVertex));
		else
		{
			const NodeCompressed* const packed = (const NodeCompressed*)file->pointer();
			for (u32 i = 0; i < count; ++i)
			{
				for (u8 k = 0; k < 4; ++k)
				{
					const u32 link = packed[i].link(k);
					nodes[i].set_link(k, link == 0x007fffff ? NodeCompressed13::LINK_MASK : link);
				}
				nodes[i].high = packed[i].high;
				nodes[i].low = packed[i].low;
				nodes[i].plane = packed[i].plane;
				nodes[i].p.xz(packed[i].p.xz());
				nodes[i].p.y(u16(packed[i].p.y()));
			}
		}
		FS.r_close(file);
		for (u32 i = 1; i < count; ++i)
			if (nodes[i].p.xz() < nodes[i - 1].p.xz())
				sorted = i;
		mask.assign(count, true);
	}

	~COldGraph() { VirtualFree(nodes, 0, MEM_RELEASE); }

	ICF const COldVertex* vertex(u32 id) const { return nodes + id; }
	ICF bool valid_vertex_id(u32 id) const { return id < count; }
	ICF bool is_accessible(u32 id) const { return valid_vertex_id(id) && mask[id] && !(g_path_context && g_path_context->masked(id)); }
	ICF void unpack_xz(const COldVertex& node, int& x, int& z) const { x = int(node.p.xz() / row); z = int(node.p.xz() % row); }
	ICF void begin(const COldVertex*, u32& from, u32& to) const { from = 0; to = 4; }
	ICF u32 value(const COldVertex* node, const u32& i) const { return node->link(u8(i)); }

	const COldVertex* lower(u32 xz) const
	{
		return std::lower_bound((const COldVertex*)nodes, (const COldVertex*)nodes + count, xz,
		                        [](const COldVertex& node, u32 value) { return node.p.xz() < value; });
	}
	const COldVertex* upper(u32 xz) const
	{
		return std::upper_bound((const COldVertex*)nodes, (const COldVertex*)nodes + count, xz,
		                        [](u32 value, const COldVertex& node) { return value < node.p.xz(); });
	}
	float plane_y(u32 id, const Fvector& p) const { return now.vertex_plane_y(CLevelGraphCheck::view(nodes[id]), p.x, p.z); }
	float distance(const Fvector& p, u32 id) const
	{
		const CLevelGraph::CVertex node = CLevelGraphCheck::view(nodes[id]);
		return now.distance(p, &node);
	}
	// squared distance from the position to the square of the node; the point of it
	float to_contour(u32 id, const Fvector& p, Fvector& point) const
	{
		const CLevelGraph::CVertex node = CLevelGraphCheck::view(nodes[id]);
		CLevelGraph::SContour contour;
		now.contour(contour, &node);
		return now.nearest(point, p, contour);
	}

	template <typename F>
	void column(int x, int z0, int z1, const F& fn) const
	{
		const u32 xz0 = u32(x) * row + u32(z0), xz1 = u32(x) * row + u32(z1);
		for (const COldVertex *I = lower(xz0), *E = nodes + count; (I != E) && (I->p.xz() <= xz1); ++I)
			fn(u32(I - nodes));
	}

	u32 vertex_id(const Fvector& position) const
	{
		const u32 xz = now.vertex_position(position).xz();
		const COldVertex *I = lower(xz), *const E = nodes + count;
		if ((I == E) || (I->p.xz() != xz))
			return u32(-1);

		u32 best = u32(I - nodes);
		float y = plane_y(best, position);
		for (++I; (I != E) && (I->p.xz() == xz); ++I)
		{
			const u32 id = u32(I - nodes);
			const float _y = plane_y(id, position);
			const bool nearer = (y <= position.y)
				? ((_y <= position.y) && (position.y - _y < position.y - y))
				: ((_y <= position.y) || (_y - position.y < y - position.y));
			if (nearer)
			{
				y = _y;
				best = id;
			}
		}
		return best;
	}

	bool by_rings(const Fvector& position, u32& result) const
	{
		const float cell = now.header().cell_size();
		const float fx = (position.x - now.header().box().min.x) / cell;
		const float fz = (position.z - now.header().box().min.z) / cell;
		if (!count || !(_abs(fx) < 1000000.f) || !(_abs(fz) < 1000000.f))
			return false;
		const int cx = iFloor(fx + .5f), cz = iFloor(fz + .5f);
		const int max_x = int(nodes[count - 1].p.xz() / row), max_z = int(row) - 1;
		int first = 0;
		if (cx < 0) first = -cx;
		else if (cx > max_x) first = cx - max_x;
		if (cz < 0) first = _max(first, -cz);
		else if (cz > max_z) first = _max(first, cz - max_z);
		const int last = _max(_max(cx, max_x - cx), _max(cz, max_z - cz));
		const u32 work_limit = count / 8 + 4096;
		u32 work = 0, selected = u32(-1);
		float best = flt_max;

		const auto scan = [&](int x, int z0, int z1)
		{
			z0 = _max(z0, 0);
			z1 = _min(z1, max_z);
			if ((x < 0) || (x > max_x) || (z0 > z1))
				return;
			work += 24;
			column(x, z0, z1, [&](u32 id)
			{
				++work;
				const float dist = distance(position, id);
				if ((dist < best) || ((dist == best) && (selected != u32(-1)) && (id < selected)))
				{
					best = dist;
					selected = id;
				}
			});
		};
		for (int k = first; k <= last; ++k)
		{
			if (!k)
				scan(cx, cz, cz);
			else
			{
				scan(cx - k, cz - k, cz + k);
				scan(cx + k, cz - k, cz + k);
				for (int x = _max(cx - k + 1, 0), x1 = _min(cx + k - 1, max_x); x <= x1; ++x)
				{
					scan(x, cz - k, cz - k);
					scan(x, cz + k, cz + k);
				}
			}
			if (work > work_limit)
				return false;
			if (selected != u32(-1))
			{
				const float safe = float(k) * cell - .02f;
				if ((safe > 0.f) && (best < safe * safe))
				{
					result = selected;
					return true;
				}
			}
		}
		result = selected;
		return selected != u32(-1);
	}

	u32 nearest_node(const Fvector& position) const
	{
		u32 result;
		if (g_ai_vertex_search == 1 && by_rings(position, result))
			return result;
		float best = flt_max;
		result = u32(-1);
		for (u32 i = 0; i < count; ++i)
		{
			const float dist = distance(position, i);
			if (dist < best)
			{
				best = dist;
				result = i;
			}
		}
		return result;
	}

	u32 guess(u32 current, const Fvector& position) const
	{
		u32 x, z;
		now.unpack_xz(now.valid_vertex_position(position) ? now.vertex_position(position) : nodes[current].p, x, z);
		Fvector best_point;
		float result_distance = to_contour(current, position, best_point);
		u32 result = current;
		const u32 x1 = _min(now.max_x(), x + 4), z1 = _min(now.max_z(), z + 4);
		for (u32 i = u32(_max(0, int(x) - 4)); i <= x1; ++i)
			for (u32 j = u32(_max(0, int(z) - 4)); j <= z1; ++j)
			{
				const u32 xz = i * row + j;
				const COldVertex *I = lower(xz), *const E = nodes + count;
				if ((I == E) || (I->p.xz() != xz))
					continue;
				u32 best = u32(I - nodes);
				float best_distance = to_contour(best, position, best_point);
				for (++I; (I != E) && (I->p.xz() == xz); ++I)
				{
					Fvector point;
					const float distance = to_contour(u32(I - nodes), position, point);
					if (distance >= best_distance)
						continue;
					best_point = point;
					best_distance = distance;
					best = u32(I - nodes);
				}
				if ((_abs(best_point.y - position.y) >= 3.f) || (result_distance <= best_distance))
					continue;
				result_distance = best_distance;
				result = best;
			}
		return result;
	}

	// vertex(current, position) for a current node that is valid
	u32 from_node(u32 current, const Fvector& position) const
	{
		if (now.valid_vertex_position(position))
		{
			if (nodes[current].p.xz() == now.vertex_position(position).xz())
				return current;
			const u32 id = vertex_id(position);
			if (valid_vertex_id(id))
			{
				for (u8 k = 0; k < 4; ++k)
					if (nodes[current].link(k) == id || nodes[id].link(k) == current)
						return id;
				const float y0 = plane_y(current, position), y1 = plane_y(id, position);
				const float d0 = position.y - y0, d1 = position.y - y1;
				if (!(position.y > y0) || ((position.y > y1) ? !(d1 - d0 > 1.f) : !(d0 - d1 > 1.f)))
					return id;
			}
		}
		const u32 guessed = guess(current, position);
		if (guessed != current)
			return guessed;

		Fvector point;
		u32 best = current;
		to_contour(current, position, point);
		float best_distance = position.distance_to_sqr(point);
		for (u8 k = 0; k < 4; ++k)
		{
			const u32 id = nodes[current].link(k);
			if (!valid_vertex_id(id))
				continue;
			to_contour(id, position, point);
			const float distance = position.distance_to_sqr(point);
			if (best_distance > distance)
			{
				best_distance = distance;
				best = id;
			}
		}
		return best;
	}

	// with_z: the second form of iterate_vertices, which leaves out the nodes outside z_min..z_max
	CListHash iterate(const Fvector& from, const Fvector& to, bool with_z, float z_min, float z_max) const
	{
		const COldVertex *I = nodes, *E = nodes + count;
		if (now.valid_vertex_position(from))
			I = lower(now.vertex_position(from).xz());
		if (now.valid_vertex_position(to))
		{
			E = upper(now.vertex_position(to).xz());
			if (E != nodes + count)
				++E;
		}
		CListHash list;
		const float cell = now.header().cell_size(), row_max = float(row - 1);
		const float f0 = (z_min - now.header().box().min.z) / cell - 1.f, f1 = (z_max - now.header().box().min.z) / cell + 2.f;
		if (with_z && ((f1 < 0.f) || (f0 > row_max) || !(f0 <= f1)))
			return list;
		const u32 z0 = (f0 > 0.f) ? u32(iFloor(f0)) : 0, z1 = (f1 < row_max) ? u32(iFloor(f1)) : row - 1;
		const auto below = [](const COldVertex& node, u32 value) { return node.p.xz() < value; };
		while (I < E)
		{
			const u32 x = I->p.xz() / row, z = I->p.xz() % row;
			if (with_z && (z < z0))
			{
				I = std::lower_bound(I, E, x * row + z0, below);
				continue;
			}
			if (with_z && (z > z1))
			{
				const u64 next = u64(x + 1) * row + z0;
				if (next > u64(u32(-1)))
					break;
				I = std::lower_bound(I, E, u32(next), below);
				continue;
			}
			list.add(u32(I - nodes));
			++I;
		}
		return list;
	}

	bool edge(u32 id) const
	{
		const COldVertex& v = nodes[id];
		for (u8 k = 0; k < 4; ++k)
			if (!valid_vertex_id(v.link(k)) && ((v.high.cover(k) < 16) || (v.low.cover(k) < 16)))
				return true;
		return false;
	}

	void covers(xr_vector<u32>& ids) const
	{
		xr_vector<u8> edges(count), points(count);
		const u32 block = 16384, blocks = (count + block - 1) / block;
		xr_parallel_for(0u, blocks, [&](u32 b)
		{
			for (u32 i = b * block, end = _min(count, i + block); i < end; ++i)
			{
				const COldVertex& v = nodes[i];
				const bool covered = (v.high.cover(0) + v.high.cover(1) + v.high.cover(2) + v.high.cover(3)) ||
					(v.low.cover(0) + v.low.cover(1) + v.low.cover(2) + v.low.cover(3));
				edges[i] = covered && edge(i);
			}
		});
		const auto cover = [&](const COldVertex& v, u8 a, u8 b)
		{
			return valid_vertex_id(v.link(a)) && valid_vertex_id(nodes[v.link(a)].link(b)) && edges[nodes[v.link(a)].link(b)];
		};
		const auto critical = [&](const COldVertex& v, u8 k, u8 a, u8 b)
		{
			return !valid_vertex_id(v.link(k)) &&
				(!valid_vertex_id(v.link(a)) || !valid_vertex_id(v.link(b)) || cover(v, a, k) || cover(v, b, k));
		};
		xr_parallel_for(0u, blocks, [&](u32 b)
		{
			for (u32 i = b * block, end = _min(count, i + block); i < end; ++i)
			{
				const COldVertex& v = nodes[i];
				points[i] = edges[i] && (critical(v, 0, 1, 3) || critical(v, 2, 1, 3) || critical(v, 1, 0, 2) || critical(v, 3, 0, 2));
			}
		});
		for (u32 i = 0; i < count; ++i)
			if (points[i])
				ids.push_back(i);
	}
};

// The path search over the old nodes: path_manager_level*.h of 2.0.84
template <typename _DataStorage, typename _dist_type, typename _index_type, typename _iteration_type>
class CPathManager<COldGraph, _DataStorage, SBaseParameters<_dist_type, _index_type, _iteration_type>, _dist_type, _index_type, _iteration_type>
	: public CPathManagerGeneric<COldGraph, _DataStorage, SBaseParameters<_dist_type, _index_type, _iteration_type>, _dist_type, _index_type, _iteration_type>
{
	typedef SBaseParameters<_dist_type, _index_type, _iteration_type> _Parameters;
	typedef CPathManagerGeneric<COldGraph, _DataStorage, _Parameters, _dist_type, _index_type, _iteration_type> inherited;

	int x1, z1, x3, z3;
	float m_distance_xz;
	const COldVertex* best_node;
	mutable u32 m_goal_check_count;

	bool goal_closed_in() const
	{
		const COldGraph* const graph = this->graph;
		const u32 count = graph->count, row = graph->row, sorted = graph->sorted;
		const u32 limit = u32(COldGraph::goal_check_node_count), table_mask = 4 * limit - 1;
		if (!graph->is_accessible(this->goal_node_index))
			return true;
		if (sorted > limit)
			return false;

		xr_vector<u32> nodes, table;
		nodes.reserve(limit);
		table.assign(table_mask + 1, u32(-1));
		const auto place = [&](const u32 n)
		{
			u32 i = (n * 2654435761u) & table_mask;
			while (table[i] != u32(-1) && table[i] != n)
				i = (i + 1) & table_mask;
			return i;
		};
		const auto add = [&](const u32 n)
		{
			if (n == this->start_node_index)
				return false;
			if (!graph->is_accessible(n))
				return true;
			const u32 i = place(n);
			if (table[i] == n)
				return true;
			if (nodes.size() >= limit)
				return false;
			table[i] = n;
			nodes.push_back(n);
			return true;
		};
		nodes.push_back(this->goal_node_index);
		table[place(this->goal_node_index)] = this->goal_node_index;
		for (u32 i = 0;;)
		{
			for (; i < nodes.size(); ++i)
			{
				const u32 id = nodes[i];
				const COldVertex* node = graph->vertex(id);
				const u32 xz = node->position().xz();
				const u32 cells[4] = {xz - row, xz + 1, xz + row, xz - 1};
				for (int k = 0; k < 4; ++k)
				{
					u32 n = node->link(u8(k));
					if (n >= sorted && n < count && graph->vertex(n)->position().xz() == cells[k])
					{
						while (n > sorted && graph->vertex(n - 1)->position().xz() == cells[k])
							--n;
					}
					else
					{
						u32 end = count;
						for (n = sorted; n < end;)
						{
							const u32 middle = n + (end - n) / 2;
							if (graph->vertex(middle)->position().xz() < cells[k])
								n = middle + 1;
							else
								end = middle;
						}
					}
					for (; n < count && graph->vertex(n)->position().xz() == cells[k]; ++n)
					{
						const COldVertex* other = graph->vertex(n);
						if (other->link(0) != id && other->link(1) != id && other->link(2) != id && other->link(3) != id)
							continue;
						if (!add(n))
							return false;
					}
				}
			}
			for (u32 n = 0; n < sorted; ++n)
				for (int k = 0; k < 4; ++k)
				{
					const u32 to = graph->vertex(n)->link(u8(k));
					if (to < count && table[place(to)] == to && !add(n))
						return false;
				}
			if (i == nodes.size())
				return true;
		}
	}

public:
	virtual ~CPathManager() {}
	IC void setup(const COldGraph* _graph, _DataStorage* _data_storage, xr_vector<_index_type>* _path,
	              const _index_type& start, const _index_type& goal, const _Parameters& parameters)
	{
		inherited::setup(_graph, _data_storage, _path, start, goal, parameters);
		m_distance_xz = _graph->now.header().cell_size();
		m_goal_check_count = u32(-1);
		if (_graph->count < u32(CLevelGraph::large_vertex_count))
			return;
		if (this->max_visited_node_count == 65500)
			this->max_visited_node_count = u32(COldGraph::large_visited_node_count);
		m_goal_check_count = u32(COldGraph::goal_check_node_count);
		int sx, sz, gx, gz;
		_graph->unpack_xz(*_graph->vertex(start), sx, sz);
		_graph->unpack_xz(*_graph->vertex(goal), gx, gz);
		const _dist_type d = m_distance_xz * _dist_type(_abs(gx - sx) + _abs(gz - sz));
		_data_storage->set_min_bucket_value(d);
		_data_storage->set_max_bucket_value(_max(3 * d + _dist_type(2000), d + _dist_type(5700)));
		_data_storage->set_sorted(false);
	}
	IC void init()
	{
		this->graph->unpack_xz(*this->graph->vertex(this->start_node_index), x1, z1);
		this->graph->unpack_xz(*this->graph->vertex(this->goal_node_index), x3, z3);
	}
	IC _dist_type evaluate(const _index_type&, const _index_type&, const u32&) { return m_distance_xz; }
	IC _dist_type estimate(const _index_type&) const { return 2 * m_distance_xz * _dist_type(_abs(x3 - x1) + _abs(z3 - z1)); }
	IC bool is_goal_reached(const _index_type& id)
	{
		if (id == this->goal_node_index)
			return true;
		best_node = this->graph->vertex(id);
		this->graph->unpack_xz(*best_node, x1, z1);
		return false;
	}
	IC bool is_limit_reached(const _iteration_type iteration_count) const
	{
		if (this->data_storage->get_visited_node_count() >= m_goal_check_count)
		{
			m_goal_check_count = u32(-1);
			if (goal_closed_in())
				return true;
		}
		return inherited::is_limit_reached(iteration_count);
	}
	IC bool is_accessible(const _index_type& id) const { return this->graph->is_accessible(id); }
	IC void begin(const _index_type&, u32& from, u32& to) { this->graph->begin(best_node, from, to); }
	IC const _index_type get_value(u32& i) const { return this->graph->value(best_node, i); }
};

// The search memory up to 2.0.85 (vertex_manager_fixed*.h): an entry for each node of the level
struct COldVertexManager
{
	template <template <typename _T> class T1>
	struct VertexManager
	{
		template <typename T2>
		struct _vertex : public T1<T2>
		{
			typedef u32 _index_type;
			u32 _index : 26;
			u32 _opened : 6;
			IC u32 index() const { return _index; }
			IC u32 opened() const { return _opened; }
		};
	};

	template <
		template <typename _T> class _vertex = CEmptyClassTemplate,
		template <typename _T1, typename _T2> class _index_vertex = CEmptyClassTemplate2,
		typename _data_storage = CBuilderAllocatorConstructor
	>
	class CDataStorage : public _data_storage::template CDataStorage<VertexManager<_vertex>::_vertex>
	{
	public:
		typedef typename _data_storage::template CDataStorage<VertexManager<_vertex>::_vertex> inherited;
		typedef typename inherited::CGraphVertex CGraphVertex;
		typedef typename CGraphVertex::_index_type _index_type;

#pragma pack(push,1)
		template <typename _path_id_type>
		struct SGraphIndexVertex : public _index_vertex<CGraphVertex, SGraphIndexVertex<_path_id_type>>
		{
			_path_id_type m_path_id;
			CGraphVertex* m_vertex;
		};
#pragma pack(pop)
		typedef u32 _path_id_type;
		typedef SGraphIndexVertex<u32> CGraphIndexVertex;

	protected:
		u32 m_current_path_id;
		CGraphIndexVertex* m_indexes;
		bool m_indexes_pages;

	public:
		IC CDataStorage(const u32 vertex_count) : inherited(vertex_count), m_current_path_id(0), m_indexes(nullptr)
		{
			const size_t bytes = size_t(vertex_count) * sizeof(CGraphIndexVertex);
			m_indexes_pages = vertex_count >= 4 * 1024 * 1024;
			if (m_indexes_pages)
			{
				m_indexes = (CGraphIndexVertex*)VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
				R_ASSERT2(m_indexes, "No memory for the test of the AI search");
			}
			else
			{
				m_indexes = xr_alloc<CGraphIndexVertex>(vertex_count);
				ZeroMemory((void*)m_indexes, bytes);
			}
		}
		virtual ~CDataStorage()
		{
			if (m_indexes_pages)
				VirtualFree(m_indexes, 0, MEM_RELEASE);
			else
				xr_free(m_indexes);
		}
		IC void init()
		{
			inherited::init();
			++m_current_path_id;
		}
		IC bool is_opened(const CGraphVertex& vertex) const { return !!vertex.opened(); }
		IC bool is_visited(const _index_type& vertex_id) const { return m_indexes[vertex_id].m_path_id == m_current_path_id; }
		IC CGraphVertex& get_node(const _index_type& vertex_id) const { return *m_indexes[vertex_id].m_vertex; }
		IC CGraphVertex& create_vertex(CGraphVertex& vertex, const _index_type& vertex_id)
		{
			m_indexes[vertex_id].m_vertex = &vertex;
			m_indexes[vertex_id].m_path_id = m_current_path_id;
			vertex._index = vertex_id;
			return vertex;
		}
		IC void add_opened(CGraphVertex& vertex) { vertex._opened = 1; }
		IC void add_closed(CGraphVertex& vertex) { vertex._opened = 0; }
		IC u32 current_path_id() const { return m_current_path_id; }
	};
};

// CGraphEngine::search as far as the level paths use it, over the old nodes in the old memory
class COldEngine
{
	typedef CAStar<GraphEngineSpace::_dist_type, CGraphEngine::CPriorityQueue, COldVertexManager, CGraphEngine::CVertexAllocator> CAlgorithm;
	CAlgorithm m_algorithm;

public:
	explicit COldEngine(u32 vertex_count) : m_algorithm(vertex_count) {}

	bool search(const COldGraph& graph, u32 start, u32 goal, xr_vector<u32>* path, const CCheckParameters& parameters)
	{
		if (start == u32(-1) || goal == u32(-1))
			return false;
		Device.Statistic->AI_Path.Begin();
		CPathManager<COldGraph, CAlgorithm::CDataStorage, CCheckParameters, GraphEngineSpace::_dist_type,
		             GraphEngineSpace::_index_type, GraphEngineSpace::_iteration_type> path_manager;
		m_algorithm.data_storage().set_min_bucket_value(GraphEngineSpace::_dist_type(0));
		m_algorithm.data_storage().set_max_bucket_value(GraphEngineSpace::_dist_type(2000));
		m_algorithm.data_storage().set_sorted(true);
		path_manager.setup(&graph, &m_algorithm.data_storage(), path, start, goal, parameters);
		const bool found = m_algorithm.find(path_manager);
		Device.Statistic->AI_Path.End();
		return found;
	}

	// what a worker took: 12 bytes a node for the search and 4 for the closed marks, both for the whole level (from 4
	// million nodes on as address space; real were the touched parts)
	static size_t worker_memory(u32 vertex_count)
	{
		return sizeof(CAlgorithm::CDataStorage) + size_t(vertex_count) * (12 + 4) +
			size_t(CGraphEngine::vertex_block) * sizeof(CAlgorithm::CDataStorage::CGraphVertex);
	}
};

void CLevelGraphCheck::plant(CLevelGraph& graph, const bool take_out)
{
	const int number = fault();
	static xr_vector<u32> kept;
	if (number == 2)
	{
		if (!take_out)
			kept.clear();
		for (u32 i = 0, n = 0; i < graph.m_count; i += 997, ++n)
		{
			u32& link = graph.m_nodes[i].m_link[1];
			if (take_out)
				link = kept[n];
			else
			{
				kept.push_back(link);
				link = CLevelGraph::no_vertex;
			}
		}
	}
	else if (number == 3)
		for (u32 i = 0; i < graph.m_count; i += 997)
		{
			CLevelGraph::CPosition& position = graph.m_nodes[i].m_position;
			position.y(u16(position.y() ^ 64));
		}
	else if (number == 4)
		std::swap(graph.m_slot[0], graph.m_slot[1]);
}

// Each node holds what the file says, and id and pointer lead to each other
u32 CLevelGraphCheck::compare_nodes(const CLevelGraph& graph, const COldGraph& old)
{
	std::atomic<u32> wrong(0);
	const u32 block = 16384, blocks = (old.count + block - 1) / block;
	xr_parallel_for(0u, blocks, [&](u32 b)
	{
		u32 bad = 0;
		for (u32 i = b * block, end = _min(old.count, i + block); i < end; ++i)
		{
			const CLevelGraph::CVertex& node = *graph.vertex(i);
			const COldVertex& was = *old.vertex(i);
			bool same = graph.valid_vertex_id(i) && graph.vertex_id(&node) == i && node.plane() == was.plane &&
				node.position().xz() == was.p.xz() && node.position().y() == was.p.y();
			for (u8 k = 0; k < 4; ++k)
			{
				const u32 link = old.valid_vertex_id(was.link(k)) ? was.link(k) : CLevelGraph::no_vertex;
				same = same && node.link(k) == link && node.high_cover(k) == was.high.cover(k) && node.low_cover(k) == was.low.cover(k);
			}
			bad += !same;
		}
		wrong += bad;
	});
	return wrong;
}

// Ids without a node: the rest of the last slot, any number behind it, "none"
u32 CLevelGraphCheck::compare_no_nodes(const CLevelGraph& graph)
{
	CCheckRandom random(77);
	const u32 count = graph.m_count;
	u32 wrong = 0;
	for (u32 i = 0; i < 100000; ++i)
	{
		const u32 id = !i ? CLevelGraph::no_vertex : (i < 50000) ? count + i - 1 : count + random.below(u32(-1) - count);
		const CLevelGraph::CVertex& node = *graph.vertex(id);
		wrong += graph.valid_vertex_id(id) || node.position().xz() != u32(-1) || node.link(0) != CLevelGraph::no_vertex ||
			node.link(3) != CLevelGraph::no_vertex || node.high_cover(0) || graph.is_accessible(id);
	}
	return wrong;
}

void CLevelGraphCheck::run(CLevelGraph& graph, LPCSTR level_name)
{
	CTimer timer;
	timer.Start();
	COldGraph old(graph);
	const u32 count = old.count;
	if (!count || count != graph.flat_vertex_count())
	{
		Msg("[AI-NODES] FAIL level=%s: %u nodes, the file has %u", level_name, graph.flat_vertex_count(), count);
		plant(graph, true);
		return;
	}
	const bool large = graph.large();
	const float cell = graph.header().cell_size();
	const Fbox box = graph.header().box();

	const u32 wrong_nodes = compare_nodes(graph, old);
	const u32 wrong_none = compare_no_nodes(graph);

	// 100,000 positions, most of them round a node, some anywhere in the level and a little beyond its border
	const auto some_position = [&](CCheckRandom& random, const bool anywhere, u32& node)
	{
		node = random.below(count);
		Fvector p = graph.vertex_position(old.vertex(node)->position());
		if (anywhere)
			p.set(random.between(box.min.x - 20.f, box.max.x + 20.f), p.y, random.between(box.min.z - 20.f, box.max.z + 20.f));
		else
			p.add(Fvector().set(random.between(-3.f, 3.f) * cell, random.between(-2.f, 3.f), random.between(-3.f, 3.f) * cell));
		return p;
	};
	std::atomic<u32> wrong_position(0), wrong_nearest(0), wrong_from(0), wrong_cell(0), on_node(0);
	xr_parallel_for(0u, 1000u, [&](u32 block)
	{
		CCheckRandom random(block + 1);
		for (u32 i = 0; i < 100; ++i)
		{
			u32 node;
			const Fvector p = some_position(random, large ? !(block % 10) && !i : !(i % 50), node);
			if (graph.valid_vertex_position(p))
			{
				const u32 id = graph.vertex_id(p);
				wrong_position += id != old.vertex_id(p);
				on_node += id != CLevelGraph::no_vertex;

				u32 x, z;
				graph.unpack_xz(graph.vertex_position(p), x, z);
				CListHash now, then, sorted_now, sorted_then;
				const auto into = [](CListHash& list) { return [&list](u32 found, const CLevelGraph::CVertex&) { list.add(found); return true; }; };
				graph.for_cell(x, z, into(now));
				const u32 xz = x * old.row + z;
				for (const COldVertex* I = old.lower(xz); I != old.nodes + count && I->p.xz() == xz; ++I)
					then.add(u32(I - old.nodes));
				graph.for_sorted_cell(xz, (i & 1) ? id : node, into(sorted_now));
				for (const COldVertex* I = std::lower_bound((const COldVertex*)old.nodes + old.sorted, (const COldVertex*)old.nodes + count, xz,
					[](const COldVertex& v, u32 value) { return v.p.xz() < value; }); I != old.nodes + count && I->p.xz() == xz; ++I)
					sorted_then.add(u32(I - old.nodes));
				wrong_cell += (now != then) || (sorted_now != sorted_then);
			}
			wrong_nearest += graph.vertex(p) != old.nearest_node(p);
		}
	});
	{
		// one thread: this one writes to the statistics of the frame
		CCheckRandom random(4711);
		for (u32 i = 0; i < 100000; ++i)
		{
			u32 node;
			const Fvector p = some_position(random, !(i % 50), node);
			wrong_from += graph.vertex(node, p) != old.from_node(node, p);
		}
	}

	// both forms of iterate_vertices, for_rect and nearby_vertices: the same nodes in the same order
	std::atomic<u32> wrong_iterate(0), wrong_rect(0), wrong_nearby(0);
	xr_parallel_for(0u, 1000u, [&](u32 i)
	{
		CCheckRandom random(i + 5000);
		u32 node;
		const Fvector p = some_position(random, !(i % 50), node);
		const Fvector half = Fvector().set(random.between(.5f, 20.f), 2.f, random.between(.5f, 20.f));
		const Fvector from = Fvector().sub(p, half), to = Fvector().add(p, half);
		CListHash all, part;
		if (!large || graph.valid_vertex_position(from) && graph.valid_vertex_position(to))
		{
			graph.iterate_vertices(from, to, [&](const CLevelGraph::CVertex& v) { all.add(graph.vertex_id(&v)); });
			graph.iterate_vertices(from, to, from.z, to.z, [&](const CLevelGraph::CVertex& v) { part.add(graph.vertex_id(&v)); });
			wrong_iterate += (all != old.iterate(from, to, false, 0.f, 0.f)) || (part != old.iterate(from, to, true, from.z, to.z));
		}

		const int cx = iFloor((p.x - box.min.x) / cell + .5f), cz = iFloor((p.z - box.min.z) / cell + .5f), r = int(random.below(20));
		CListHash now, then;
		graph.for_rect(cx - r, cx + r, cz - r, cz + r, [&](u32 id, const CLevelGraph::CVertex&) { now.add(id); return true; });
		const int z0 = _max(cz - r, 0), z1 = _min(cz + r, int(old.row) - 1);
		const int last_x = int(old.nodes[count - 1].p.xz() / old.row);
		if (z0 <= z1)
			for (int x = _max(cx - r, 0); x <= _min(cx + r, last_x); ++x)
				old.column(x, z0, z1, [&](u32 id) { then.add(id); });
		wrong_rect += now != then;

		const float radius = random.between(.5f, 12.f);
		xr_vector<CLevelGraph::CVertex*> near_nodes;
		graph.nearby_vertices(p, radius, near_nodes);
		CListHash near_now, near_then;
		for (const CLevelGraph::CVertex* v : near_nodes)
			near_now.add(graph.vertex_id(v));
		const int reach = iFloor(radius / cell) + 2;
		for (int x = _max(cx - reach, 0); x <= _min(cx + reach, last_x); ++x)
			if (_max(cz - reach, 0) <= _min(cz + reach, int(old.row) - 1))
				old.column(x, _max(cz - reach, 0), _min(cz + reach, int(old.row) - 1), [&](u32 id)
				{
					if (graph.vertex_position(old.vertex(id)->position()).distance_to_xz_sqr(p) < _sqr(radius))
						near_then.add(id);
				});
		wrong_nearby += near_now != near_then;
	});

	// cover points: those the cover manager made from the new nodes, and those the old code makes from the old ones
	xr_vector<u32> covers_then, covers_now;
	old.covers(covers_then);
	{
		xr_vector<CCoverPoint*> points;
		ai().cover_manager().covers().all(points);
		for (const CCoverPoint* point : points)
			if (!point->m_is_smart_cover)
				covers_now.push_back(point->level_vertex_id());
		std::sort(covers_now.begin(), covers_now.end());
	}
	const bool same_covers = covers_now == covers_then;

	// 1,000 paths, half of them near and half across the level (400 m on a large one). Old and new take turns in going
	// first; of up to three passes the fastest counts
	const u32 path_count = 1000;
	xr_vector<CCheckWay> ways;
	{
		CCheckRandom random(99);
		while (ways.size() < path_count)
		{
			const u32 start = random.below(count);
			const float reach = large && (ways.size() & 1) ? 400.f : 100.f;
			Fvector p = graph.vertex_position(old.vertex(start)->position());
			p.add(Fvector().set(random.between(-reach, reach), 0.f, random.between(-reach, reach)));
			const u32 goal = (!large && (ways.size() & 1)) ? random.below(count) : old.nearest_node(p);
			CCheckWay way;
			way.start = start;
			way.goal = goal;
			way.found = way.found_closed = false;
			ways.push_back(way);
		}
	}
	const CCheckParameters parameters(
		type_max(GraphEngineSpace::_dist_type), GraphEngineSpace::_iteration_type(-1), large ? 200000 : 65500);
	CGraphEngine& engine = ai().graph_engine();
	COldEngine old_engine(count);
	xr_vector<u32> path_then, path_now;
	u32 wrong_path = 0, found = 0, passes = 0;
	u64 ticks_then = u64(-1), ticks_now = u64(-1);
	const float paths_from = timer.GetElapsed_sec();
	for (; passes < 3 && (!passes || timer.GetElapsed_sec() - paths_from < 15.f); ++passes)
	{
		u64 sum_then = 0, sum_now = 0;
		for (u32 i = 0; i < path_count; ++i)
		{
			bool ok_then = false, ok_now = false;
			for (u32 turn = 0; turn < 2; ++turn)
			{
				const u64 start = CPU::QPC();
				if ((turn ^ i ^ passes) & 1)
				{
					ok_now = engine.search(graph, ways[i].start, ways[i].goal, &path_now, parameters);
					sum_now += CPU::QPC() - start;
				}
				else
				{
					ok_then = old_engine.search(old, ways[i].start, ways[i].goal, &path_then, parameters);
					sum_then += CPU::QPC() - start;
				}
			}
			if (passes)
				continue;
			found += ok_then;
			ways[i].found = ok_then;
			if (ok_then)
				ways[i].path = path_then;
			wrong_path += (ok_now != ok_then) || (ok_now && path_now != path_then);
		}
		ticks_then = _min(ticks_then, sum_then);
		ticks_now = _min(ticks_now, sum_now);
	}
	const double ms_then = double(ticks_then) * 1000. / double(CPU::qpc_freq), ms_now = double(ticks_now) * 1000. / double(CPU::qpc_freq);
	// 5 percent are left for what else runs on the PC
	const bool slower = ms_now > ms_then * 1.05;

	plant(graph, true);

	const bool pass = !wrong_nodes && !wrong_none && !wrong_position && !wrong_nearest && !wrong_from && !wrong_cell &&
		!wrong_iterate && !wrong_rect && !wrong_nearby && same_covers && !wrong_path && found && !slower;
	string_path world;
	Msg("[AI-NODES] %s level=%s paged=%d nodes=%u fault=%d; wrong: nodes %u, ids without node %u, positions %u of 100000 (%u on a node), "
	    "nearest %u of 100000, from a node %u of 100000, cells %u, iterate %u of 1000, rect %u of 1000, nearby %u of 1000, "
	    "covers %s (old %u new %u), paths %u of %u (%u found); path ms old %.1f new %.1f%s, best of %u; %.1f s",
	    pass ? "PASS" : "FAIL", level_name, FS.exist(world, "$level$", "level.rsgworld") ? 1 : 0, count, fault() > 1 ? fault() : 0,
	    wrong_nodes, wrong_none, u32(wrong_position), u32(on_node), u32(wrong_nearest), u32(wrong_from), u32(wrong_cell), u32(wrong_iterate),
	    u32(wrong_rect), u32(wrong_nearby), same_covers ? "same" : "DIFFER", u32(covers_then.size()), u32(covers_now.size()), wrong_path,
	    path_count, found, ms_then, ms_now, slower ? " SLOWER" : "", passes, timer.GetElapsed_sec());

	run_search(graph, old, old_engine, ways, parameters, level_name);
}

// The search memory takes any number of 32 bits, and pages for which no tile is left count as closed
u32 CLevelGraphCheck::compare_numbers()
{
	const u32 tiles = 64;
	CGraphEngine engine(tiles << 15);
	auto& storage = engine.m_algorithm->data_storage();
	typedef std::decay<decltype(storage)>::type::CGraphVertex CSearchVertex;
	CCheckRandom random(2026);
	xr_vector<u32> pages, ids;
	xr_vector<const CSearchVertex*> vertices;
	u32 wrong = 0;
	for (u32 round = 0; round < 3; ++round)
	{
		storage.init();
		for (const u32 id : ids)
			wrong += storage.is_visited(id);
		ids.clear();
		vertices.clear();
		pages.clear();
		pages.push_back((1 << 17) - 1);
		while (pages.size() < tiles)
		{
			const u32 page = random.below(1 << 17);
			if (std::find(pages.begin(), pages.end(), page) == pages.end())
				pages.push_back(page);
		}
		for (u32 i = 0; i < 5000; ++i)
		{
			const u32 id = (pages[i % tiles] << 15) + random.below(1 << 15);
			if (std::find(ids.begin(), ids.end(), id) != ids.end())
				continue;
			wrong += storage.is_visited(id);
			ids.push_back(id);
			vertices.push_back(&storage.create_vertex(fault() == 7 ? id & 0x03ffffff : id));
		}
		for (u32 i = 0; i < ids.size(); ++i)
		{
			wrong += !storage.is_visited(ids[i]) || &storage.get_node(ids[i]) != vertices[i] || vertices[i]->index() != ids[i];
			const u32 other = ids[i] ^ (1 << 26);
			if (std::find(pages.begin(), pages.end(), other >> 15) == pages.end())
				wrong += !storage.is_visited(other) || storage.is_opened(storage.get_node(other));
		}
	}
	return wrong;
}

// With one search tile a path stays in the page where it starts, and is found if the old one does
u32 CLevelGraphCheck::compare_few_tiles(const CLevelGraph& graph, const xr_vector<CCheckWay>& ways, const CCheckParameters& parameters)
{
	CGraphEngine engine(1);
	xr_vector<u32> path;
	u32 wrong = 0;
	for (u32 i = 0; i < 100; ++i)
	{
		const CCheckWay& way = ways[i];
		const auto stays = [&](const xr_vector<u32>& nodes)
		{
			for (const u32 id : nodes)
				if ((id >> 15) != (way.start >> 15))
					return false;
			return true;
		};
		if (engine.search(graph, way.start, way.goal, &path, parameters))
			wrong += !stays(path);
		else
			wrong += way.found && stays(way.path);
	}
	return wrong;
}

void CLevelGraphCheck::run_search(CLevelGraph& graph, COldGraph& old, COldEngine& old_engine, xr_vector<CCheckWay>& ways,
                                  const CCheckParameters& parameters, LPCSTR level_name)
{
	CTimer timer;
	timer.Start();
	const u32 worker_count = 8, way_count = ways.size();

	// Each way once more with every 16th node of its path closed: one thread, old and new
	u32 wrong_one = 0, found = 0, found_closed = 0, closed_count = 0;
	xr_vector<u32> path;
	for (CCheckWay& way : ways)
	{
		for (u32 i = 8; i + 1 < way.path.size(); i += 16)
			if (way.path[i] != way.start && way.path[i] != way.goal)
				way.closed.push_back(way.path[i]);
		closed_count += way.closed.size();

		for (const u32 id : way.closed)
			old.mask[id] = false;
		way.found_closed = old_engine.search(old, way.start, way.goal, &path, parameters);
		if (way.found_closed)
			way.path_closed = path;
		for (const u32 id : way.closed)
			old.mask[id] = true;

		graph.set_mask_no_check(way.closed);
		const bool ok = ai().graph_engine().search(graph, way.start, way.goal, &path, parameters);
		graph.clear_mask_no_check(way.closed);
		wrong_one += (ok != way.found_closed) || (ok && path != way.path_closed);
		found += way.found;
		found_closed += way.found_closed;
	}

	// The workers of mt_paths 8, as path_batch makes them
	const u32 count = graph.flat_vertex_count();
	xr_vector<CPathContext*> contexts;
	for (u32 i = 0; i < worker_count; ++i)
		contexts.push_back(xr_new<CPathContext>(fault() == 5 ? 1u : _max(count, u32(ai().game_graph().header().vertex_count()))));
	const double first_mb = double(contexts[0]->memory()) / 1048576.;

	std::atomic<u32> wrong_open(0), wrong_closed(0), wrong_marks(0);
	// with_closed: each way with and without its closed nodes in turn, and half of the closed ones stay for open_all()
	const auto work = [&](const bool with_closed)
	{
		std::atomic<u32> next(0);
		const u32 jobs = with_closed ? way_count * 2 : way_count;
		const u64 start = CPU::QPC();
		xr_parallel_for(0u, worker_count, [&](u32 worker)
		{
			CPathContext* const previous = g_path_context;
			CPathContext& context = *contexts[worker];
			g_path_context = &context;
			xr_vector<u32> result;
			for (u32 job; (job = next++) < jobs;)
			{
				const CCheckWay& way = ways[with_closed ? job / 2 : job];
				const bool closed = with_closed && !(job & 1);
				if (fault() != 6)
					context.open_all();
				if (closed)
					graph.set_mask_no_check(way.closed);
				const bool ok = context.engine->search(graph, way.start, way.goal, &result, parameters);
				if (closed)
				{
					wrong_closed += (ok != way.found_closed) || (ok && result != way.path_closed);
					for (const u32 id : way.closed)
						wrong_marks += graph.is_accessible(id);
					if (job & 2)
						graph.clear_mask_no_check(way.closed);
				}
				else
				{
					wrong_open += (ok != way.found) || (ok && result != way.path);
					for (const u32 id : way.closed)
						wrong_marks += !graph.is_accessible(id);
				}
			}
			g_path_context = previous;
		});
		return double(CPU::QPC() - start) * 1000. / double(CPU::qpc_freq);
	};
	double ms = work(false);
	ms = _min(ms, work(false));
	work(true);

	size_t most = 0, sum = 0;
	u32 tiles = 0;
	const u32 tile_count = contexts[0]->engine->m_algorithm->data_storage().tile_count();
	for (CPathContext*& context : contexts)
	{
		const size_t bytes = context->memory();
		most = _max(most, bytes);
		sum += bytes;
		tiles = _max(tiles, context->engine->m_algorithm->data_storage().tiles_used());
		xr_delete(context);
	}
	// a small level has less to save than the two tables and the empty tile take
	const size_t before = COldEngine::worker_memory(count);
	const bool more = most > before + 2 * 1024 * 1024;

	const u32 wrong_numbers = compare_numbers();
	const u32 wrong_few = compare_few_tiles(graph, ways, parameters);

	const bool pass = !wrong_one && !wrong_open && !wrong_closed && !wrong_marks && !wrong_numbers && !wrong_few && found &&
		closed_count && !more;
	Msg("[AI-SEARCH] %s level=%s nodes=%u fault=%d; wrong: one thread with closed nodes %u of %u (%u found, %u nodes closed), "
	    "%u workers %u of %u (%u found), with closed nodes %u of %u, closed marks %u, 32-bit numbers %u, one tile %u of 100; "
	    "%u workers %.1f ms; a worker %.1f MB at first, %.1f MB at most%s (%u of %u search tiles), all %.1f MB, before %.1f MB a worker; %.1f s",
	    pass ? "PASS" : "FAIL", level_name, count, fault() > 1 ? fault() : 0, wrong_one, way_count, found_closed, closed_count,
	    worker_count, u32(wrong_open), 2 * way_count + way_count, found, u32(wrong_closed), way_count, u32(wrong_marks),
	    wrong_numbers, wrong_few, worker_count, ms, first_mb, double(most) / 1048576., more ? " MORE" : "", tiles, tile_count,
	    double(sum) / 1048576., double(before) / 1048576., timer.GetElapsed_sec());
}

void CLevelGraphCheck::page(CLevelGraph& graph, const u32 entry)
{
	const u32 first = entry << CLevelGraph::slot_shift;
	CLevelGraph::CVertex* const nodes = graph.any_vertex(first);
	CLevelGraph::CVertex* changed = nullptr;
	if (fault() == 8)
		for (u32 i = CLevelGraph::slot_size / 4; !changed && i < CLevelGraph::slot_size; ++i)
			if (nodes[i].position().xz() != u32(-1))
				changed = nodes + i;
	if (changed)
		changed->m_position.xz(changed->position().xz() + 1);

	u32 count = 0, wrong_ids = 0, wrong_pointers = 0, links = 0, over_edge = 0, wrong_links = 0;
	for (u32 i = 0; i < CLevelGraph::slot_size; ++i)
	{
		const u32 id = first + i;
		if (!graph.valid_vertex_id(id))
			continue;
		++count;
		wrong_ids += graph.vertex_id(graph.vertex_position(id)) != id;
		wrong_pointers += graph.vertex(nodes + i) != id;
		for (int side = 0; side < 4; ++side)
		{
			const u32 to = nodes[i].link(side);
			if (to == CLevelGraph::no_vertex)
				continue;
			++links;
			const bool other_page = (to >> CLevelGraph::slot_shift) != entry;
			over_edge += other_page;
			if (!graph.valid_vertex_id(to))
				wrong_links += !other_page || graph.m_slot[to >> CLevelGraph::slot_shift]; // else it is not loaded
			else
				wrong_links += graph.any_vertex(to)->link((side + 2) & 3) != id;
		}
	}
	if (changed)
		changed->m_position.xz(changed->position().xz() - 1);
	Msg("[AI-NODES] PAGE %s entry=%u nodes=%u links=%u over_edge=%u wrong_ids=%u wrong_pointers=%u wrong_links=%u fault=%d",
		count && !wrong_ids && !wrong_pointers && !wrong_links ? "PASS" : "FAIL", entry, count, links, over_edge, wrong_ids, wrong_pointers, wrong_links,
		fault() > 1 ? fault() : 0);

	// The first link over each edge to a page that is there
	for (int side = 0; side < 4; ++side)
		for (u32 i = 0; i < CLevelGraph::slot_size; ++i)
		{
			const u32 to = nodes[i].link(side);
			if (to != CLevelGraph::no_vertex && (to >> CLevelGraph::slot_shift) != entry && graph.valid_vertex_id(to))
			{
				page_edge(graph, first + i, side);
				break;
			}
		}
}

// from has a link over the edge of its page. Start and goal lie up to 20 nodes behind the edge on either side, and links
// lead from the one to the other, so there is a path
void CLevelGraphCheck::page_edge(const CLevelGraph& graph, const u32 from, const int side)
{
	const auto away = [&graph](u32 id, const int direction)
	{
		const u32 page = id >> CLevelGraph::slot_shift;
		for (u32 step = 0; step < 20; ++step)
		{
			const u32 next = graph.any_vertex(id)->link(direction);
			if (next == CLevelGraph::no_vertex || (next >> CLevelGraph::slot_shift) != page)
				break;
			id = next;
		}
		return id;
	};
	const u32 start = away(from, (side + 2) & 3), goal = away(graph.any_vertex(from)->link(side), side);
	const CCheckParameters parameters(
		type_max(GraphEngineSpace::_dist_type), GraphEngineSpace::_iteration_type(-1), 65500);
	xr_vector<u32> path;
	bool found;
	if (fault() == 9)
	{
		CGraphEngine one_page(1);
		found = one_page.search(graph, start, goal, &path, parameters);
	}
	else
		found = ai().graph_engine().search(graph, start, goal, &path, parameters);

	u32 wrong_steps = 0, in_start = 0, in_goal = 0;
	for (u32 i = 0; i < path.size(); ++i)
	{
		in_start += (path[i] >> CLevelGraph::slot_shift) == (start >> CLevelGraph::slot_shift);
		in_goal += (path[i] >> CLevelGraph::slot_shift) == (goal >> CLevelGraph::slot_shift);
		if (!i)
			continue;
		bool linked = false;
		for (int k = 0; k < 4; ++k)
			linked = linked || graph.any_vertex(path[i - 1])->link(k) == path[i];
		wrong_steps += !linked;
	}
	const bool ends = !path.empty() && path.front() == start && path.back() == goal;
	Msg("[AI-NODES] EDGE %s from=%u to=%u side=%d found=%d ends=%d nodes=%u in_start=%u in_goal=%u wrong_steps=%u fault=%d",
		found && ends && in_start && in_goal && !wrong_steps ? "PASS" : "FAIL", start, goal, side, found ? 1 : 0, ends ? 1 : 0,
		u32(path.size()), in_start, in_goal, wrong_steps, fault() > 1 ? fault() : 0);
}

namespace level_graph_check
{
	bool wanted() { return CLevelGraphCheck::fault() > 0; }

	void plant(CLevelGraph& graph)
	{
		if (wanted() && !graph.paged())
			CLevelGraphCheck::plant(graph, false);
	}

	void run(CLevelGraph& graph, LPCSTR level_name)
	{
		if (wanted() && !graph.paged())
			CLevelGraphCheck::run(graph, level_name);
	}

	void page(CLevelGraph& graph, const u32 entry)
	{
		if (wanted())
			CLevelGraphCheck::page(graph, entry);
	}
}
