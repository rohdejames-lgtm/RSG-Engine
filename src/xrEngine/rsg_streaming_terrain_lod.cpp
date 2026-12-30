#include "stdafx.h"

#ifndef DEDICATED_SERVER
#include "rsg_streaming_terrain_lod.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace rsg_streaming::terrain_lod
{
namespace
{
constexpr unsigned grid_side = 1001;
constexpr unsigned cells_per_patch = 40;
constexpr float sample_metres = 10.f;
constexpr float patch_metres = cells_per_patch * sample_metres;
constexpr size_t grid_bytes = size_t(grid_side) * grid_side * sizeof(float);
constexpr std::array<unsigned, tier_count> steps{10, 5, 1};
struct DistanceProfile
{
	std::array<float, tier_count> enter;
	std::array<float, tier_count> leave;
};
constexpr std::array<DistanceProfile, 3> distance_profiles{{
	{{0.f, 1000.f, 400.f}, {0.f, 1240.f, 560.f}},
	{{0.f, 1400.f, 600.f}, {0.f, 1640.f, 760.f}},
	{{0.f, 2200.f, 1000.f}, {0.f, 2440.f, 1160.f}},
}};

constexpr unsigned patch_cap(float radius)
{
	// A circle is bounded by its enclosing square. Each axis has at most
	// floor(diameter / patch spacing) + 1 patch centers, including the edges.
	const auto span = static_cast<unsigned>(2 * radius / patch_metres) + 1;
	return span * span;
}

constexpr const DistanceProfile& profile(ChunkDistance distance)
{
	return distance_profiles[static_cast<unsigned>(distance)];
}

constexpr auto& largest_profile = profile(ChunkDistance::high);
constexpr auto& default_profile = profile(ChunkDistance::normal);
static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559);
static_assert(dimension * cells_per_patch + 1 == grid_side);

template<typename Element>
HRESULT upload(ID3D11Device& device, const std::vector<Element>& data, UINT binding, ID3D11Buffer** buffer)
{
	D3D11_BUFFER_DESC desc{};
	desc.ByteWidth = static_cast<UINT>(data.size() * sizeof(Element));
	desc.Usage = D3D11_USAGE_IMMUTABLE;
	desc.BindFlags = binding;
	D3D11_SUBRESOURCE_DATA source{};
	source.pSysMem = data.data();
	return device.CreateBuffer(&desc, &source, buffer);
}

unsigned patch_axis(float world)
{
	return std::min(static_cast<unsigned>((std::clamp(world, world_min, world_max) - world_min) / patch_metres),
		static_cast<unsigned>(dimension - 1));
}
}

const char shaders[] = R"(
cbuffer Camera : register(b0) { row_major float4x4 view_projection; };
struct Output
{
    float4 position : SV_POSITION;
    float4 color : COLOR;
    float3 world : TEXCOORD0;
    float view_depth : TEXCOORD1;
};
Output vertex(float3 position : POSITION, float4 color : COLOR)
{
    Output result;
    result.position = mul(float4(position, 1), view_projection);
    result.color = color;
    result.world = position;
    result.view_depth = result.position.w;
    return result;
}
float4 pixel(Output input) : SV_TARGET
{
    float3 normal = normalize(cross(ddx(input.world), ddy(input.world)));
    if (normal.y < 0) normal = -normal;
    float light = 0.74 + 0.31 * saturate(dot(normal, normalize(float3(-0.42, 0.78, -0.46))));
    float fog = 0.78 * smoothstep(450, 7000, input.view_depth);
    return float4(lerp(input.color.rgb * light, float3(0.61, 0.72, 0.75), fog), input.color.a);
}

Texture2D terrain_atlas : register(t0);
SamplerState atlas_sampler : register(s0);

float4 pixel_atlas(Output input) : SV_TARGET
{
    float2 uv = (input.world.xz + 5000.0) / 10000.0;
    float3 authored = terrain_atlas.Sample(atlas_sampler, uv).rgb;
    float3 normal = normalize(cross(ddx(input.world), ddy(input.world)));
    if (normal.y < 0) normal = -normal;
    float light = 0.87 + 0.18 * saturate(dot(normal, normalize(float3(-0.42, 0.78, -0.46))));
    return float4(authored * light, input.color.a);
}
)";

Terrain::Pattern Terrain::make_pattern(unsigned step)
{
	Pattern result;
	constexpr unsigned n = cells_per_patch;
	std::array<UINT, (n + 1) * (n + 1)> numbers;
	numbers.fill(UINT_MAX);
	const auto vertex = [&result, &numbers](unsigned x, unsigned z)
	{
		auto& index = numbers[z * (cells_per_patch + 1) + x];
		if (index == UINT_MAX)
		{
			index = static_cast<UINT>(result.points.size());
			result.points.push_back({x, z});
		}
		return index;
	};
	const auto triangle = [&result](UINT a, UINT b, UINT c)
	{
		result.indices.push_back(a);
		result.indices.push_back(b);
		result.indices.push_back(c);
	};
	const unsigned first = step == 1 ? 0 : step;
	const unsigned last = n - first;
	for (unsigned z = first; z < last; z += step)
		for (unsigned x = first; x < last; x += step)
		{
			const auto a = vertex(x, z);
			const auto b = vertex(x + step, z);
			const auto c = vertex(x, z + step);
			const auto d = vertex(x + step, z + step);
			triangle(a, c, b);
			triangle(b, c, d);
		}
	if (step == 1)
		return result;

	// Keep the same 10 m perimeter at every tier. Four strips join it to the coarse
	// interior. Adjacent strips share one corner diagonal and adjacent patches
	// share every perimeter vertex, including its exact elevation.
	for (unsigned edge = 0; edge != 4; ++edge)
	{
		const auto edge_vertex = [edge, &vertex](unsigned across, unsigned depth)
		{
			switch (edge)
			{
			case 0: return vertex(across, depth);
			case 1: return vertex(cells_per_patch - depth, across);
			case 2: return vertex(cells_per_patch - across, cells_per_patch - depth);
			default: return vertex(depth, cells_per_patch - across);
			}
		};
		for (unsigned anchor = step; anchor < n; anchor += step)
		{
			const auto inner = edge_vertex(anchor, step);
			const unsigned begin = anchor == step ? 0 : anchor;
			const unsigned end = anchor + step == n ? n : anchor + step;
			for (unsigned outer = begin; outer < end; ++outer)
				triangle(inner, edge_vertex(outer + 1, 0), edge_vertex(outer, 0));
			if (end != n)
				triangle(inner, edge_vertex(end, step), edge_vertex(end, 0));
		}
	}
	return result;
}

float Terrain::sample(unsigned x, unsigned z) const
{
	return samples_[size_t(z) * grid_side + x];
}

void Terrain::append_vertices(unsigned patch, Tier tier, std::vector<Vertex>& destination) const
{
	const auto base_x = (patch % dimension) * cells_per_patch;
	const auto base_z = (patch / dimension) * cells_per_patch;
	for (const auto& point : patterns_[tier].points)
	{
		const unsigned x = static_cast<unsigned>(base_x) + point.x;
		const unsigned z = static_cast<unsigned>(base_z) + point.z;
		const float y = sample(x, z);
		const float dx = sample(std::min(x + 1, grid_side - 1), z) - sample(x ? x - 1 : x, z);
		const float dz = sample(x, std::min(z + 1, grid_side - 1)) - sample(x, z ? z - 1 : z);
		const float rock = std::clamp((std::sqrt(dx * dx + dz * dz) - 1.5f) / 20.f, 0.f, 1.f);
		const float elevation = std::clamp(y / 240.f, -1.f, 1.f);
		const float r = 0.31f + 0.16f * rock + 0.05f * elevation;
		const float g = 0.39f - 0.015f * rock + 0.05f * elevation;
		const float b = 0.22f + 0.09f * rock + 0.04f * elevation;
		const float tier_alpha = (static_cast<unsigned>(tier) + 1.f) / 4.f;
		destination.push_back({world_min + x * sample_metres, y, world_min + z * sample_metres, r, g, b, tier_alpha});
	}
}

bool Terrain::initialize(ID3D11Device& device, const char* path, std::ofstream& log)
{
	const auto fail = [&log, path](const char* reason, HRESULT code = S_OK)
	{
		log << "terrain_lod_failed " << reason << " file " << path << " hresult " << code << std::endl;
		return false;
	};
	const DWORD attributes = GetFileAttributesA(path);
	if (attributes == INVALID_FILE_ATTRIBUTES || attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
		return fail("height_file_unavailable");

	std::ifstream input(path, std::ios::binary | std::ios::ate);
	constexpr std::streamoff expected_size = 24 + grid_bytes;
	if (input.tellg() != expected_size)
		return fail("height_file_size");
	input.seekg(0);
	char magic[8]{};
	UINT side = 0;
	std::array<float, 3> grid{};
	input.read(magic, sizeof(magic));
	input.read(reinterpret_cast<char*>(&side), sizeof(side));
	input.read(reinterpret_cast<char*>(grid.data()), sizeof(float) * grid.size());
	if (!input || std::memcmp(magic, "RSGLOD01", sizeof(magic)) || side != grid_side ||
		grid[0] != world_min || grid[1] != world_min || grid[2] != sample_metres)
		return fail("height_file_header");
	samples_.resize(size_t(grid_side) * grid_side);
	input.read(reinterpret_cast<char*>(samples_.data()), grid_bytes);
	if (!input || input.peek() != EOF)
		return fail("height_file_payload");

	float world_low = std::numeric_limits<float>::max();
	float world_high = -world_low;
	for (float y : samples_)
	{
		if (!std::isfinite(y) || std::abs(y) > 10000.f)
			return fail("height_file_elevation");
		world_low = std::min(world_low, y);
		world_high = std::max(world_high, y);
	}
	if (world_high - world_low < 1.f)
		return fail("height_file_flat");

	for (unsigned tier = 0; tier != tier_count; ++tier)
		patterns_[tier] = make_pattern(steps[tier]);
	const auto& far_pattern = patterns_[far_tier];
	{
		std::vector<Vertex> far_vertices;
		std::vector<UINT> far_indices;
		far_vertices.reserve(far_pattern.points.size() * patch_count);
		far_indices.reserve(far_pattern.indices.size() * patch_count);
		for (unsigned i = 0; i != patch_count; ++i)
		{
			const unsigned x = static_cast<unsigned>(i % dimension) * cells_per_patch;
			const unsigned z = static_cast<unsigned>(i / dimension) * cells_per_patch;
			float low = world_high, high = world_low;
			for (unsigned local_z = 0; local_z <= cells_per_patch; ++local_z)
				for (unsigned local_x = 0; local_x <= cells_per_patch; ++local_x)
				{
					const float y = sample(x + local_x, z + local_z);
					low = std::min(low, y);
					high = std::max(high, y);
				}
			patches_[i].bounds = DirectX::BoundingBox(
				{world_min + x * sample_metres + patch_metres / 2.f, (low + high) / 2.f,
					world_min + z * sample_metres + patch_metres / 2.f},
				{patch_metres / 2.f, (high - low) / 2.f + 0.1f, patch_metres / 2.f});
			const auto base = static_cast<UINT>(far_vertices.size());
			append_vertices(i, far_tier, far_vertices);
			for (UINT index : far_pattern.indices)
				far_indices.push_back(base + index);
		}
		HRESULT status = upload(device, far_vertices, D3D11_BIND_VERTEX_BUFFER, far_vertices_.GetAddressOf());
		if (SUCCEEDED(status))
			status = upload(device, far_indices, D3D11_BIND_INDEX_BUFFER, indices_[far_tier].GetAddressOf());
		if (FAILED(status))
			return fail("far_buffers", status);
		activity_.geometry_bytes = far_vertices.size() * sizeof(Vertex) + far_indices.size() * sizeof(UINT);
	}
	for (Tier tier : {mid_tier, near_tier})
	{
		const auto& pattern = patterns_[tier];
		const HRESULT status = upload(device, pattern.indices, D3D11_BIND_INDEX_BUFFER, indices_[tier].GetAddressOf());
		if (FAILED(status))
			return fail("detail_indices", status);
		activity_.geometry_bytes += pattern.indices.size() * sizeof(UINT);
		byte_cap_ += patch_cap(largest_profile.leave[tier]) * pattern.points.size() * sizeof(Vertex);
	}
	scratch_.reserve(patterns_[near_tier].points.size());
	activity_.resident[far_tier] = patch_count;
	activity_.peak_resident[far_tier] = patch_count;
	activity_.peak_geometry_bytes = activity_.geometry_bytes;
	byte_cap_ += activity_.geometry_bytes;
	log << "terrain_lod_mesh height_samples " << samples_.size() << " cpu_height_bytes " << grid_bytes
		<< " elevation_min_m " << world_low << " elevation_max_m " << world_high
		<< " world_width_m " << world_max - world_min << " patch_m " << patch_metres
		<< " far_patches " << patch_count << " far_spacing_m " << steps[far_tier] * sample_metres
		<< " mid_spacing_m " << steps[mid_tier] * sample_metres << " near_spacing_m " << sample_metres
		<< " shared_edge_spacing_m " << sample_metres
		<< " far_triangles_per_patch " << far_pattern.indices.size() / 3
		<< " mid_triangles_per_patch " << patterns_[mid_tier].indices.size() / 3
		<< " near_triangles_per_patch " << patterns_[near_tier].indices.size() / 3
		<< " near_enter_m " << default_profile.enter[near_tier] << " near_leave_m " << default_profile.leave[near_tier]
		<< " mid_enter_m " << default_profile.enter[mid_tier] << " mid_leave_m " << default_profile.leave[mid_tier]
		<< " distance_to_patch_center 1 near_cache_cap " << patch_cap(default_profile.leave[near_tier])
		<< " mid_cache_cap " << patch_cap(default_profile.leave[mid_tier]) << " uploads_per_update_cap " << upload_limit
		<< " max_near_cache_cap " << patch_cap(largest_profile.leave[near_tier])
		<< " max_mid_cache_cap " << patch_cap(largest_profile.leave[mid_tier])
		<< " geometry_gpu_cap_bytes " << byte_cap_ << std::endl;
	return true;
}

bool Terrain::load_atlas(ID3D11Device& device, ID3D11DeviceContext& context, const char* path, std::ofstream& log)
{
	const auto fail = [&log, path](const char* reason, HRESULT code = S_OK)
	{
		log << "outlands_atlas_failed " << reason << " file " << path << " hresult " << code << std::endl;
		return false;
	};
	const DWORD attributes = GetFileAttributesA(path);
	if (attributes == INVALID_FILE_ATTRIBUTES || attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
		return fail("atlas_file_unavailable");

	std::ifstream input(path, std::ios::binary | std::ios::ate);
	const auto length = input.tellg();
	input.seekg(0);
	char magic[8]{};
	UINT width = 0, height = 0;
	input.read(magic, sizeof(magic));
	input.read(reinterpret_cast<char*>(&width), sizeof(width));
	input.read(reinterpret_cast<char*>(&height), sizeof(height));
	constexpr UINT max_extent = 2048, bytes_per_pixel = 4;
	if (!input || std::memcmp(magic, "RSGTEX01", sizeof(magic)) || !width || !height ||
		width > max_extent || height > max_extent)
		return fail("atlas_file_header");
	const UINT payload_bytes = width * height * bytes_per_pixel;
	if (length != std::streamoff(sizeof(magic) + sizeof(width) + sizeof(height) + payload_bytes))
		return fail("atlas_file_size");
	std::vector<char> pixels(payload_bytes);
	input.read(pixels.data(), payload_bytes);
	if (!input || input.peek() != EOF)
		return fail("atlas_file_payload");

	D3D11_TEXTURE2D_DESC texture_desc{};
	texture_desc.Width = width;
	texture_desc.Height = height;
	texture_desc.ArraySize = 1;
	texture_desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	texture_desc.SampleDesc.Count = 1;
	texture_desc.Usage = D3D11_USAGE_DEFAULT;
	texture_desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
	texture_desc.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
	Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
	HRESULT status = device.CreateTexture2D(&texture_desc, nullptr, texture.GetAddressOf());
	if (SUCCEEDED(status))
		status = device.CreateShaderResourceView(texture.Get(), nullptr, atlas_.GetAddressOf());
	if (FAILED(status))
		return fail("atlas_texture", status);

	D3D11_SAMPLER_DESC sampler{};
	sampler.Filter = D3D11_FILTER_ANISOTROPIC;
	sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
	sampler.MaxAnisotropy = 8;
	sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
	sampler.MaxLOD = D3D11_FLOAT32_MAX;
	status = device.CreateSamplerState(&sampler, atlas_sampler_.GetAddressOf());
	if (FAILED(status))
		return fail("atlas_sampler", status);

	context.UpdateSubresource(texture.Get(), 0, nullptr, pixels.data(), width * bytes_per_pixel, 0);
	context.GenerateMips(atlas_.Get());
	status = device.GetDeviceRemovedReason();
	if (FAILED(status))
		return fail("atlas_upload", status);
	texture->GetDesc(&texture_desc);
	log << "outlands_atlas_uploaded file " << path << " width " << width << " height " << height
		<< " rgba_bytes " << payload_bytes << " mip_levels " << texture_desc.MipLevels << std::endl;
	return true;
}

float Terrain::ground(float x, float z) const
{
	const float sx = (std::clamp(x, world_min, world_max) - world_min) / sample_metres;
	const float sz = (std::clamp(z, world_min, world_max) - world_min) / sample_metres;
	const unsigned ix = std::min(static_cast<unsigned>(sx), grid_side - 2);
	const unsigned iz = std::min(static_cast<unsigned>(sz), grid_side - 2);
	const float u = sx - ix, v = sz - iz;
	const float b = sample(ix + 1, iz), c = sample(ix, iz + 1);
	if (u + v <= 1.f)
	{
		const float a = sample(ix, iz);
		return a + (b - a) * u + (c - a) * v;
	}
	const float d = sample(ix + 1, iz + 1);
	return d + (b - d) * (1.f - v) + (c - d) * (1.f - u);
}

Tier Terrain::tier_at(float x, float z) const
{
	return patches_[patch_axis(z) * dimension + patch_axis(x)].display;
}

void Terrain::set_chunk_distance(ChunkDistance distance)
{
	chunk_distance_ = static_cast<unsigned>(distance) <= static_cast<unsigned>(ChunkDistance::high) ?
		distance : ChunkDistance::normal;
}

bool Terrain::update(ID3D11Device& device, float x, float z, std::ofstream& log)
{
	const auto& radii = profile(chunk_distance_);
	// A smaller setting drops its old detail immediately. The wider leave band
	// still applies to camera motion after this update.
	const auto& retirement_radius = chunk_distance_ < applied_chunk_distance_ ? radii.enter : radii.leave;
	struct Candidate { unsigned patch; Tier tier; float rank; };
	std::array<Candidate, upload_limit> candidates{};
	unsigned selected = 0;
	activity_.pending = 0;
	for (unsigned i = 0; i != patch_count; ++i)
	{
		auto& patch = patches_[i];
		const float dx = patch.bounds.Center.x - x;
		const float dz = patch.bounds.Center.z - z;
		const float squared_distance = dx * dx + dz * dz;
		for (Tier tier : {near_tier, mid_tier})
		{
			auto& buffer = patch.vertices[tier];
			if (buffer)
			{
				if (squared_distance > retirement_radius[tier] * retirement_radius[tier])
				{
					buffer.Reset();
					--activity_.resident[tier];
					++activity_.retired[tier];
					activity_.geometry_bytes -= patterns_[tier].points.size() * sizeof(Vertex);
				}
				continue;
			}
			if (squared_distance > radii.enter[tier] * radii.enter[tier])
				continue;
			++activity_.pending;
			const Candidate candidate{i, tier, squared_distance +
				(tier == mid_tier ? radii.enter[near_tier] * radii.enter[near_tier] : 0.f)};
			unsigned slot = std::min(selected, upload_limit - 1);
			if (selected == upload_limit && candidate.rank >= candidates[slot].rank)
				continue;
			while (slot && candidate.rank < candidates[slot - 1].rank)
			{
				candidates[slot] = candidates[slot - 1];
				--slot;
			}
			candidates[slot] = candidate;
			selected = std::min(selected + 1, upload_limit);
		}
	}
	for (unsigned i = 0; i != selected; ++i)
	{
		const auto& candidate = candidates[i];
		const auto tier = candidate.tier;
		const auto bytes = patterns_[tier].points.size() * sizeof(Vertex);
		if (activity_.resident[tier] >= patch_cap(radii.leave[tier]) || activity_.geometry_bytes + bytes > byte_cap_)
		{
			log << "terrain_lod_failed geometry_cache_cap tier " << tier << std::endl;
			return false;
		}
		scratch_.clear();
		append_vertices(candidate.patch, tier, scratch_);
		const HRESULT status = upload(device, scratch_, D3D11_BIND_VERTEX_BUFFER,
			patches_[candidate.patch].vertices[tier].GetAddressOf());
		if (FAILED(status))
		{
			log << "terrain_lod_failed detail_upload patch " << candidate.patch << " tier " << tier
				<< " hresult " << status << std::endl;
			return false;
		}
		--activity_.pending;
		++activity_.uploaded[tier];
		++activity_.resident[tier];
		activity_.geometry_bytes += bytes;
		activity_.peak_resident[tier] = std::max(activity_.peak_resident[tier], activity_.resident[tier]);
	}
	for (auto& patch : patches_)
	{
		const Tier next = patch.vertices[near_tier] ? near_tier : patch.vertices[mid_tier] ? mid_tier : far_tier;
		activity_.promotions += next > patch.display;
		activity_.demotions += next < patch.display;
		patch.display = next;
	}
	activity_.max_uploads_in_frame = std::max(activity_.max_uploads_in_frame, selected);
	activity_.peak_geometry_bytes = std::max(activity_.peak_geometry_bytes, activity_.geometry_bytes);
	applied_chunk_distance_ = chunk_distance_;
	return true;
}

FrameDraw Terrain::draw(ID3D11DeviceContext& context, const DirectX::BoundingFrustum& frustum) const
{
	FrameDraw frame;
	if (atlas_)
	{
		context.PSSetShaderResources(0, 1, atlas_.GetAddressOf());
		context.PSSetSamplers(0, 1, atlas_sampler_.GetAddressOf());
	}
	constexpr UINT stride = sizeof(Vertex), offset = 0;
	const UINT far_indices = static_cast<UINT>(patterns_[far_tier].indices.size());
	bool far_bound = false;
	unsigned far_begin = 0, far_length = 0;
	const auto submit_far = [&]()
	{
		if (!far_length)
			return;
		if (!far_bound)
		{
			context.IASetVertexBuffers(0, 1, far_vertices_.GetAddressOf(), &stride, &offset);
			context.IASetIndexBuffer(indices_[far_tier].Get(), DXGI_FORMAT_R32_UINT, 0);
			far_bound = true;
		}
		context.DrawIndexed(far_length * far_indices, far_begin * far_indices, 0);
		++frame.calls;
		frame.patches[far_tier] += far_length;
		frame.triangles[far_tier] += far_length * (far_indices / 3);
		far_length = 0;
	};
	for (unsigned i = 0; i != patch_count; ++i)
	{
		const auto& patch = patches_[i];
		const bool visible = frustum.Intersects(patch.bounds);
		if (visible && patch.display == far_tier)
		{
			if (!far_length)
				far_begin = i;
			++far_length;
			continue;
		}
		submit_far();
		if (!visible)
			continue;
		const auto tier = patch.display;
		const UINT count = static_cast<UINT>(patterns_[tier].indices.size());
		context.IASetVertexBuffers(0, 1, patch.vertices[tier].GetAddressOf(), &stride, &offset);
		context.IASetIndexBuffer(indices_[tier].Get(), DXGI_FORMAT_R32_UINT, 0);
		context.DrawIndexed(count, 0, 0);
		far_bound = false;
		++frame.calls;
		++frame.patches[tier];
		frame.triangles[tier] += count / 3;
	}
	submit_far();
	ID3D11Buffer* unbound = nullptr;
	context.IASetVertexBuffers(0, 1, &unbound, &stride, &offset);
	context.IASetIndexBuffer(nullptr, DXGI_FORMAT_UNKNOWN, 0);
	return frame;
}

void Terrain::release()
{
	atlas_sampler_.Reset();
	atlas_.Reset();
	for (auto& patch : patches_)
	{
		patch.vertices[mid_tier].Reset();
		patch.vertices[near_tier].Reset();
	}
	for (auto& buffer : indices_)
		buffer.Reset();
	far_vertices_.Reset();
	activity_.resident.fill(0);
	activity_.geometry_bytes = 0;
}
}
#endif
