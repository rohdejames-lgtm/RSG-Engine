#pragma once

#pragma warning(push)
#pragma warning(disable:4995)
#include <algorithm>
#include "../../xrEngine/rsg_portable_terrain.h"
#pragma warning(pop)

namespace rsg_r4
{
// The deferred static shaders unpack D3DCOLOR vectors and signed short UVs.
struct JunctionVertex
{
	Fvector position;
	u32 normal, tangent, binormal, color;
	s16 u, v;
};

static_assert(sizeof(JunctionVertex) == 32);
using JunctionTriangle = std::array<JunctionVertex, 3>;

inline u32 pack_junction_direction(const Fvector& direction, u32 alpha)
{
	const auto pack = [](float component)
	{
		return static_cast<u32>((_max(-1.f, _min(1.f, component)) + 1.f) * 127.5f + 0.5f);
	};
	return color_rgba(pack(direction.x), pack(direction.y), pack(direction.z), alpha);
}

inline JunctionTriangle pack_junction_triangle(const Fvector& a, const Fvector& b, const Fvector& c)
{
	Fvector ab, ac, normal, tangent, binormal;
	normal.crossproduct(ab.sub(b, a), ac.sub(c, a)).normalize_safe();
	tangent.set(fabsf(normal.x) < 0.9f ? 1.f : 0.f, 0.f, fabsf(normal.x) < 0.9f ? 0.f : 1.f);
	Fvector parallel;
	parallel.mul(normal, tangent.dotproduct(normal));
	tangent.sub(parallel).normalize_safe();
	binormal.crossproduct(tangent, normal);
	const u32 packed_normal = pack_junction_direction(normal, 255);
	const u32 packed_tangent = pack_junction_direction(tangent, 0);
	const u32 packed_binormal = pack_junction_direction(binormal, 0);
	const u32 white = color_rgba(255, 255, 255, 255);
	return {{{a, packed_normal, packed_tangent, packed_binormal, white, 0, 0},
		{b, packed_normal, packed_tangent, packed_binormal, white, 0, 0},
		{c, packed_normal, packed_tangent, packed_binormal, white, 0, 0}}};
}

namespace portable = rsg_streaming::portable_terrain;

inline bool pack_portable_uv(float local_axis, std::int32_t origin_axis, s16& result)
{
	constexpr int repeat_metres = 4;
	const auto origin_phase = (origin_axis % repeat_metres + repeat_metres) % repeat_metres;
	const double packed = (double(local_axis) + origin_phase) * 256.0;
	if (!portable::detail::finite_coordinate(packed) ||
		packed < (std::numeric_limits<s16>::min)() || packed > (std::numeric_limits<s16>::max)())
		return false;
	result = static_cast<s16>(packed);
	return true;
}

template <std::size_t FaceCount>
struct PortableJunctionMesh
{
	portable::CellId id;
	std::int32_t origin_x, origin_y, origin_z;
	std::array<JunctionTriangle, FaceCount> triangles;
	std::size_t corners = 0;
};

using PortableJunctionCell = PortableJunctionMesh<portable::triangle_count>;

template <typename Source, std::size_t FaceCount>
inline bool pack_portable_cell(const Source& source, PortableJunctionMesh<FaceCount>& result)
{
	static_assert(FaceCount == std::tuple_size_v<decltype(source.triangles)>);
	result.id = source.id;
	result.origin_x = source.origin_x;
	result.origin_y = source.origin_y;
	result.origin_z = source.origin_z;
	result.corners = 0;
	for (std::size_t face = 0; face < source.triangles.size(); ++face)
	{
		const auto& indices = source.triangles[face];
		std::array<Fvector, 3> positions;
		for (std::size_t corner = 0; corner < indices.size(); ++corner)
		{
			if (indices[corner] >= source.vertices.size())
				return false;
			const auto& point = source.vertices[indices[corner]];
			positions[corner].set(point.x, point.y, point.z);
		}

		auto triangle = pack_junction_triangle(positions[0], positions[1], positions[2]);
		for (auto& vertex : triangle)
			if (!pack_portable_uv(vertex.position.x, source.origin_x, vertex.u) ||
				!pack_portable_uv(vertex.position.z, source.origin_z, vertex.v))
				return false;
		result.triangles[face] = triangle;
		result.corners += triangle.size();
	}
	return true;
}

struct SeamSample
{
	double world_x, world_z;
	u32 height_bits;
	s16 u, v;
};

using PortableSeam = std::array<std::optional<SeamSample>, portable::vertices_per_side>;

inline bool validate_portable_cell(
	const portable::Cell& source, const PortableJunctionCell& packed, bool west, PortableSeam& seam)
{
	using portable::detail::float_bits;
	if (packed.corners != 384 || packed.id.x != source.id.x || packed.id.z != source.id.z ||
		packed.origin_x != source.origin_x || packed.origin_y != 0 || packed.origin_z != source.origin_z)
		return false;

	std::array<bool, portable::vertices_per_side> sampled{};
	for (std::size_t face = 0; face < packed.triangles.size(); ++face)
	{
		const auto& triangle = packed.triangles[face];
		const auto& a = triangle[0].position;
		const auto& b = triangle[1].position;
		const auto& c = triangle[2].position;
		if ((b.z - a.z) * (c.x - a.x) - (b.x - a.x) * (c.z - a.z) <= 0.f)
			return false;

		for (std::size_t corner = 0; corner < triangle.size(); ++corner)
		{
			const auto& vertex = triangle[corner];
			const auto& p = vertex.position;
			const auto& original = source.vertices[source.triangles[face][corner]];
			if (float_bits(p.x) != float_bits(original.x) || float_bits(p.y) != float_bits(original.y) ||
				float_bits(p.z) != float_bits(original.z))
				return false;

			if (p.x != (west ? float(portable::cell_side) : 0.f))
				continue;
			const auto index = static_cast<std::size_t>(p.z / portable::sample_step);
			if (index >= seam.size())
				return false;
			const SeamSample sample{double(packed.origin_x) + p.x, double(packed.origin_z) + p.z,
				float_bits(p.y), vertex.u, vertex.v};
			if (sample.world_x != -2250.0 || sample.world_z != -106.0 + index * portable::sample_step ||
				sample.u != (west ? 4608 : 512) || sample.v != 512 + index * 512)
				return false;

			const auto& prior = seam[index];
			if (west)
				seam[index] = sample;
			else if (!prior || sample.world_x != prior->world_x || sample.world_z != prior->world_z ||
				sample.height_bits != prior->height_bits || prior->u - sample.u != 4 * 1024 || sample.v != prior->v)
				return false;
			sampled[index] = true;
		}
	}
	return std::all_of(sampled.begin(), sampled.end(), [](bool present) { return present; });
}
}
