#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <numeric>
#include <set>
#include <vector>

// Shorter index lists for a skinned mesh that only throws a shadow. The vertices are never changed: a list uses some
// of them. A corner is taken out only while every corner of the full mesh stays within the wanted distance of what is
// left, and a difference of the bone weights counts as distance too, so the lists hold in every pose.
namespace caster_simplify
{
struct Vertex
{
	float p[3];
	uint16_t bone[4];
	float weight[4];
};

struct Level
{
	uint32_t offset, triangles; // in the common index list
	uint32_t vertices; // how many different ones it uses
	float error; // metres: no corner of the full mesh is farther from this level
};

// Joints move apart by about this much where a limb bends: metres for a whole difference of the weights
constexpr float JointReach = 0.1f;
constexpr float Targets[] = { 0.f, 0.002f, 0.005f, 0.012f, 0.025f };
constexpr uint32_t LevelCount = sizeof(Targets) / sizeof(Targets[0]);

struct Vec
{
	float x, y, z;
};
inline Vec sub(const Vec& a, const Vec& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline float dot(const Vec& a, const Vec& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec cross(const Vec& a, const Vec& b)
{
	return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}

// The nearest point of a triangle, as the shares of its corners; returns the square of the distance
inline float nearest(const Vec& p, const Vec& a, const Vec& b, const Vec& c, float (&s)[3])
{
	const Vec ab = sub(b, a), ac = sub(c, a), ap = sub(p, a);
	const float d1 = dot(ab, ap), d2 = dot(ac, ap);
	float v = 0.f, w = 0.f;
	const Vec bp = sub(p, b), cp = sub(p, c);
	const float d3 = dot(ab, bp), d4 = dot(ac, bp), d5 = dot(ab, cp), d6 = dot(ac, cp);
	const float va = d3 * d6 - d5 * d4, vb = d5 * d2 - d1 * d6, vc = d1 * d4 - d3 * d2;
	if (d1 <= 0.f && d2 <= 0.f)
		;
	else if (d3 >= 0.f && d4 <= d3)
		v = 1.f;
	else if (d6 >= 0.f && d5 <= d6)
		w = 1.f;
	else if (vc <= 0.f && d1 >= 0.f && d3 <= 0.f)
		v = d1 - d3 > 0.f ? d1 / (d1 - d3) : 0.f;
	else if (vb <= 0.f && d2 >= 0.f && d6 <= 0.f)
		w = d2 - d6 > 0.f ? d2 / (d2 - d6) : 0.f;
	else if (va <= 0.f && d4 - d3 >= 0.f && d5 - d6 >= 0.f)
	{
		const float sum = (d4 - d3) + (d5 - d6);
		w = sum > 0.f ? (d4 - d3) / sum : 0.f;
		v = 1.f - w;
	}
	else
	{
		const float sum = va + vb + vc;
		if (sum > 0.f)
		{
			v = vb / sum;
			w = vc / sum;
		}
	}
	s[0] = 1.f - v - w;
	s[1] = v;
	s[2] = w;
	const Vec d = { ap.x - ab.x * v - ac.x * w, ap.y - ab.y * v - ac.y * w, ap.z - ab.z * v - ac.z * w };
	return dot(d, d);
}

class Simplifier
{
	struct Quadric
	{
		double a = 0, b = 0, c = 0, d = 0, e = 0, f = 0, g = 0, h = 0, i = 0, j = 0, area = 0;
		void add(const Quadric& q)
		{
			a += q.a; b += q.b; c += q.c; d += q.d; e += q.e; f += q.f; g += q.g; h += q.h; i += q.i; j += q.j;
			area += q.area;
		}
		double at(const Vec& p) const
		{
			const double x = p.x, y = p.y, z = p.z;
			return a * x * x + 2 * b * x * y + 2 * c * x * z + d * y * y + 2 * e * y * z + f * z * z +
				2 * (g * x + h * y + i * z) + j;
		}
	};
	struct Candidate
	{
		float cost;
		uint32_t u;
		bool operator<(const Candidate& other) const { return cost != other.cost ? cost < other.cost : u < other.u; }
	};
	static constexpr uint32_t None = ~0u;

	const std::vector<Vertex>& source;
	std::vector<uint32_t> original; // of a corner: its first vertex in the mesh
	std::vector<Vec> P;
	std::vector<uint32_t> tris; // corners of the living triangles
	std::vector<uint32_t> first, around; // of a corner: its triangles
	std::vector<uint32_t> next, last; // of a corner: the corners it stands for, itself first
	std::vector<Quadric> Q;
	std::vector<uint8_t> locked, touched;
	std::vector<uint32_t> fan; // triangles of a trial, as corners
	std::vector<uint32_t> ring_u, ring_v;

	const Vertex& vertex(uint32_t corner) const { return source[original[corner]]; }

	void index_triangles()
	{
		first.assign(P.size() + 1, 0);
		for (const uint32_t c : tris)
			++first[c + 1];
		for (size_t i = 0; i < P.size(); ++i)
			first[i + 1] += first[i];
		around.resize(tris.size());
		std::vector<uint32_t> at(first.begin(), first.end() - 1);
		for (uint32_t i = 0; i < tris.size(); ++i)
			around[at[tris[i]]++] = i / 3;
	}

	void neighbours(uint32_t u, std::vector<uint32_t>& ring) const
	{
		ring.clear();
		for (uint32_t i = first[u]; i < first[u + 1]; ++i)
			for (uint32_t k = 0; k < 3; ++k)
			{
				const uint32_t c = tris[around[i] * 3 + k];
				if (c != u && std::find(ring.begin(), ring.end(), c) == ring.end())
					ring.push_back(c);
			}
	}

	// Half of the sum of what the weights differ by, between a corner and a point of a triangle
	float weights_apart(uint32_t corner, const uint32_t* tri, const float (&s)[3]) const
	{
		uint16_t bones[16];
		float sums[16];
		uint32_t count = 0;
		const auto add = [&](const Vertex& v, float share)
		{
			for (uint32_t i = 0; i < 4; ++i)
			{
				if (v.weight[i] == 0.f)
					continue;
				uint32_t k = 0;
				while (k < count && bones[k] != v.bone[i])
					++k;
				if (k == count)
				{
					bones[count] = v.bone[i];
					sums[count++] = 0.f;
				}
				sums[k] += v.weight[i] * share;
			}
		};
		add(vertex(corner), 1.f);
		for (uint32_t k = 0; k < 3; ++k)
			add(vertex(tri[k]), -s[k]);
		float sum = 0.f;
		for (uint32_t k = 0; k < count; ++k)
			sum += std::fabs(sums[k]);
		return sum * 0.5f;
	}

	float apart(uint32_t corner, const uint32_t* tri, float best) const
	{
		float s[3];
		const float distance = nearest(P[corner], P[tri[0]], P[tri[1]], P[tri[2]], s);
		if (!(distance < best * best))
			return best;
		const float error = std::sqrt(distance) + JointReach * weights_apart(corner, tri, s);
		return error < best ? error : best;
	}

	// May u go to v? Both have fresh triangles
	bool allowed(uint32_t u, uint32_t v, float target)
	{
		neighbours(v, ring_v);
		uint32_t common = 0, shared = 0;
		for (const uint32_t c : ring_u)
			common += std::find(ring_v.begin(), ring_v.end(), c) != ring_v.end();

		fan.clear();
		for (uint32_t i = first[u]; i < first[u + 1]; ++i)
		{
			uint32_t t[3];
			std::memcpy(t, &tris[around[i] * 3], sizeof(t));
			if (t[0] == v || t[1] == v || t[2] == v)
			{
				++shared;
				continue;
			}
			const Vec before = cross(sub(P[t[1]], P[t[0]]), sub(P[t[2]], P[t[0]]));
			for (uint32_t& c : t)
				if (c == u)
					c = v;
			const Vec after = cross(sub(P[t[1]], P[t[0]]), sub(P[t[2]], P[t[0]]));
			const float turn = dot(before, after);
			// The side a triangle shows must stay: only one side is drawn
			if (!(turn > 0.f) || turn * turn < 0.1f * dot(before, before) * dot(after, after))
				return false;
			fan.insert(fan.end(), t, t + 3);
		}
		// Only a plain surface around the edge, and nothing may be folded flat
		if (shared != 2 || common != 2 || fan.empty())
			return false;
		for (uint32_t i = first[v]; i < first[v + 1]; ++i)
		{
			const uint32_t* const t = &tris[around[i] * 3];
			if (t[0] != u && t[1] != u && t[2] != u)
				fan.insert(fan.end(), t, t + 3);
		}
		// What u stands for, then what its neighbours stand for: that may lie on the triangles that change
		if (!close(u, None, target))
			return false;
		for (const uint32_t c : ring_u)
			if (!close(c, u, target))
				return false;
		return true;
	}

	// Is everything the corner stands for near the trial fan, or near its own triangles that stay?
	bool close(uint32_t corner, uint32_t without, float target) const
	{
		// A neighbour itself stays where it is
		for (uint32_t c = without == None ? corner : next[corner]; c != None; c = next[c])
		{
			float best = target;
			if (without != None && !touched[corner])
				for (uint32_t i = first[corner]; i < first[corner + 1] && best >= target; ++i)
				{
					const uint32_t* const t = &tris[around[i] * 3];
					if (t[0] != without && t[1] != without && t[2] != without)
						best = apart(c, t, best);
				}
			for (size_t i = 0; i < fan.size() && best >= target; i += 3)
				best = apart(c, &fan[i], best);
			if (best >= target)
				return false;
		}
		return true;
	}

	// One round: corners whose surroundings nothing has changed yet. Returns how many went away
	uint32_t round(float target)
	{
		index_triangles();
		touched.assign(P.size(), 0);
		std::vector<Candidate> order;
		const auto cost = [&](uint32_t u, uint32_t v)
		{
			const Vec d = sub(P[u], P[v]);
			const double flat = Q[u].area > 0 ? std::fabs(Q[u].at(P[v])) / Q[u].area : 0;
			return float(flat + 1e-3 * dot(d, d));
		};
		for (uint32_t u = 0; u < P.size(); ++u)
		{
			if (locked[u] || first[u] == first[u + 1])
				continue;
			float best = 1e30f;
			for (uint32_t i = first[u]; i < first[u + 1]; ++i)
				for (uint32_t k = 0; k < 3; ++k)
				{
					const uint32_t v = tris[around[i] * 3 + k];
					if (v != u)
						best = (std::min)(best, cost(u, v));
				}
			if (best < target * target)
				order.push_back({ best, u });
		}
		std::sort(order.begin(), order.end());

		uint32_t gone = 0;
		std::vector<uint32_t> to(P.size());
		std::iota(to.begin(), to.end(), 0u);
		for (const Candidate& candidate : order)
		{
			const uint32_t u = candidate.u;
			if (touched[u])
				continue;
			neighbours(u, ring_u);
			std::vector<uint32_t>& ends = ring_u;
			std::sort(ends.begin(), ends.end(), [&](uint32_t a, uint32_t b)
			{
				const float ca = cost(u, a), cb = cost(u, b);
				return ca != cb ? ca < cb : a < b;
			});
			uint32_t tries = 3;
			for (const uint32_t v : ends)
			{
				if (touched[v])
					continue;
				if (!tries-- || !(cost(u, v) < target * target))
					break;
				if (!allowed(u, v, target))
					continue;
				to[u] = v;
				Q[v].add(Q[u]);
				next[last[v]] = u;
				last[v] = last[u];
				touched[u] = touched[v] = 1;
				for (const uint32_t c : ring_u)
					touched[c] = 1;
				++gone;
				break;
			}
		}
		if (gone)
		{
			size_t kept = 0;
			for (size_t i = 0; i < tris.size(); i += 3)
			{
				const uint32_t a = to[tris[i]], b = to[tris[i + 1]], c = to[tris[i + 2]];
				if (a == b || b == c || a == c)
					continue;
				tris[kept] = a;
				tris[kept + 1] = b;
				tris[kept + 2] = c;
				kept += 3;
			}
			tris.resize(kept);
		}
		return gone;
	}

	// How far the farthest corner of the full mesh is from the triangles that are left
	float measure(float target)
	{
		index_triangles();
		float worst = 0.f;
		for (uint32_t v = 0; v < P.size(); ++v)
		{
			if (first[v] == first[v + 1])
				continue;
			ring_u.clear();
			for (uint32_t c = v; c != None; c = next[c])
			{
				float best = 1e3f;
				for (uint32_t i = first[v]; i < first[v + 1]; ++i)
					best = apart(c, &tris[around[i] * 3], best);
				if (best > target)
				{
					if (ring_u.empty())
						neighbours(v, ring_u);
					for (const uint32_t r : ring_u)
						for (uint32_t i = first[r]; i < first[r + 1]; ++i)
							best = apart(c, &tris[around[i] * 3], best);
				}
				worst = (std::max)(worst, best);
			}
		}
		return worst;
	}

public:
	explicit Simplifier(const std::vector<Vertex>& vertices) : source(vertices) {}

	// False for a list that is not one of this mesh. stop: give up
	template <typename Stop>
	bool run(const uint16_t* indices, uint32_t index_count, std::vector<uint16_t>& out, Level (&levels)[LevelCount],
		Stop&& stop)
	{
		const uint32_t count = uint32_t(source.size());
		index_count -= index_count % 3;
		for (uint32_t i = 0; i < index_count; ++i)
			if (indices[i] >= count)
				return false;

		// Vertices that differ only in normal or texture are one corner
		std::vector<uint32_t> sorted(count), corner(count);
		std::iota(sorted.begin(), sorted.end(), 0u);
		const auto compare = [&](uint32_t a, uint32_t b) { return std::memcmp(&source[a], &source[b], sizeof(Vertex)); };
		std::sort(sorted.begin(), sorted.end(), [&](uint32_t a, uint32_t b)
		{
			const int c = compare(a, b);
			return c ? c < 0 : a < b;
		});
		for (uint32_t i = 0; i < count; ++i)
		{
			if (!i || compare(sorted[i - 1], sorted[i]))
			{
				original.push_back(sorted[i]);
				const float* const p = source[sorted[i]].p;
				if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2]))
					return false;
				P.push_back({ p[0], p[1], p[2] });
			}
			corner[sorted[i]] = uint32_t(original.size() - 1);
		}

		struct Edge
		{
			uint64_t key;
			bool operator<(const Edge& other) const { return key < other.key; }
		};
		std::vector<Edge> edges;
		std::set<std::array<uint32_t, 3>> known;
		std::vector<uint32_t> back(P.size(), None); // of a corner: its twin on the back of a cloth drawn from both sides
		tris.reserve(index_count);
		edges.reserve(index_count);
		for (uint32_t i = 0; i < index_count; i += 3)
		{
			uint32_t t[3] = { corner[indices[i]], corner[indices[i + 1]], corner[indices[i + 2]] };
			if (t[0] == t[1] || t[1] == t[2] || t[0] == t[2])
				continue; // covers nothing in any pose
			const uint32_t k0 = t[0] < t[1] ? (t[0] < t[2] ? 0 : 2) : (t[1] < t[2] ? 1 : 2);
			if (!known.insert({ t[k0], t[(k0 + 1) % 3], t[(k0 + 2) % 3] }).second)
				continue; // the same triangle once more
			if (known.count({ t[k0], t[(k0 + 2) % 3], t[(k0 + 1) % 3] }))
				for (uint32_t& c : t)
				{
					if (back[c] == None)
					{
						back[c] = uint32_t(P.size());
						original.push_back(uint32_t(original[c]));
						P.push_back(Vec(P[c]));
					}
					c = back[c];
				}
			tris.insert(tris.end(), t, t + 3);
			for (uint32_t k = 0; k < 3; ++k)
				edges.push_back({ uint64_t(t[k]) << 32 | t[(k + 1) % 3] });
		}

		const uint32_t corners = uint32_t(P.size());
		next.assign(corners, None);
		last.resize(corners);
		std::iota(last.begin(), last.end(), 0u);
		locked.assign(corners, 0);
		Q.resize(corners);
		for (size_t i = 0; i < tris.size(); i += 3)
		{
			const uint32_t* const t = &tris[i];
			const Vec n = cross(sub(P[t[1]], P[t[0]]), sub(P[t[2]], P[t[0]]));
			const float length = std::sqrt(dot(n, n));
			if (!(length > 0.f))
				continue;
			const double x = n.x / length, y = n.y / length, z = n.z / length, w = length;
			const double d = -(x * P[t[0]].x + y * P[t[0]].y + z * P[t[0]].z);
			Quadric q;
			q.a = w * x * x; q.b = w * x * y; q.c = w * x * z; q.d = w * y * y; q.e = w * y * z; q.f = w * z * z;
			q.g = w * x * d; q.h = w * y * d; q.i = w * z * d; q.j = w * d * d;
			q.area = w;
			for (uint32_t k = 0; k < 3; ++k)
				Q[t[k]].add(q);
		}

		// Corners at an open border or where more than two triangles meet at an edge stay: no gap opens to the
		// next mesh of the body
		std::sort(edges.begin(), edges.end());
		for (size_t i = 0; i < edges.size(); ++i)
		{
			const uint64_t key = edges[i].key;
			const bool twice = (i && edges[i - 1].key == key) || (i + 1 < edges.size() && edges[i + 1].key == key);
			if (twice || !std::binary_search(edges.begin(), edges.end(), Edge{ key << 32 | key >> 32 }))
				locked[uint32_t(key)] = locked[uint32_t(key >> 32)] = 1;
		}

		out.clear();
		for (uint32_t level = 0; level < LevelCount; ++level)
		{
			const float target = Targets[level];
			if (target > 0.f)
				for (uint32_t i = 0; i < 64; ++i)
				{
					if (stop())
						return false;
					if (round(target) <= P.size() / 500)
						break;
				}
			levels[level].offset = uint32_t(out.size());
			levels[level].triangles = uint32_t(tris.size() / 3);
			levels[level].error = target > 0.f ? measure(target) : 0.f;
			levels[level].vertices = 0;
			std::vector<uint8_t> used(count, 0);
			for (const uint32_t c : tris)
			{
				const uint32_t v = original[c];
				levels[level].vertices += !used[v];
				used[v] = 1;
				out.push_back(uint16_t(v));
			}
		}
		return !tris.empty();
	}
};
}
