#pragma once
// Finds the first of the points added so far that lies within eps of another one in x, y and z: the answer of a
// search through all of them in their order, with no search through all of them.
// No engine code, tests/vertex_grid compares it with that search.
#include <cmath>
#include <cstdint>
#include <vector>

namespace CDB
{
	template <class Point>
	class vertex_grid
	{
		static constexpr unsigned none = 0xffffffff;

		const float m_eps;
		const double m_cell; // side of a cell: most points lie more than eps from its borders
		std::vector<unsigned> m_first; // by hash of the cell, the point added last
		std::vector<unsigned> m_next; // by point, the one added before it with the same hash

		static bool finite(const Point& p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }

		int64_t cell(double at) const
		{
			const double limit = 4e18, c = std::floor(at / m_cell);
			return int64_t(c < -limit ? -limit : c > limit ? limit : c);
		}

		size_t slot(int64_t x, int64_t y, int64_t z) const
		{
			uint64_t h = uint64_t(x) * 0x9e3779b97f4a7c15ull;
			h = (h ^ (h >> 32) ^ uint64_t(y)) * 0xc2b2ae3d27d4eb4full;
			h = (h ^ (h >> 32) ^ uint64_t(z)) * 0x165667b19e3779f9ull;
			return size_t(h ^ (h >> 32)) & (m_first.size() - 1);
		}

		void link(const Point& p, unsigned index)
		{
			unsigned& first = m_first[slot(cell(p.x), cell(p.y), cell(p.z))];
			m_next[index] = first;
			first = index;
		}

	public:
		explicit vertex_grid(float eps) : m_eps(eps), m_cell(double(eps) * 16), m_first(1024, none) {}

		// Index of the first point like p, or points.size()
		template <class Points>
		unsigned find(const Points& points, const Point& p) const
		{
			unsigned best = unsigned(points.size());
			if (!finite(p))
				return best; // a difference to it is never below eps
			// The test below rounds, the cells must not be narrower than what it lets pass
			const double reach = double(m_eps) * 1.001;
			const int64_t x0 = cell(p.x - reach), x1 = cell(p.x + reach);
			const int64_t y0 = cell(p.y - reach), y1 = cell(p.y + reach);
			const int64_t z0 = cell(p.z - reach), z1 = cell(p.z + reach);
			for (int64_t x = x0; x <= x1; ++x)
				for (int64_t y = y0; y <= y1; ++y)
					for (int64_t z = z0; z <= z1; ++z)
						for (unsigned i = m_first[slot(x, y, z)]; i != none; i = m_next[i])
							if (i < best && std::fabs(points[i].x - p.x) < m_eps && std::fabs(points[i].y - p.y) < m_eps &&
								std::fabs(points[i].z - p.z) < m_eps)
								best = i;
			return best;
		}

		// After points.push_back()
		template <class Points>
		void added(const Points& points)
		{
			const unsigned index = unsigned(points.size()) - 1;
			m_next.resize(points.size(), none);
			if (points.size() > m_first.size())
			{
				m_first.assign(m_first.size() * 4, none);
				for (unsigned i = 0; i < index; ++i)
					if (finite(points[i]))
						link(points[i], i);
			}
			if (finite(points[index]))
				link(points[index], index);
		}
	};
}
