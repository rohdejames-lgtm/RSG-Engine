#pragma once

#include <array>
#include <d3d11.h>
#include <directxcollision.h>
#include <fstream>
#include <vector>
#include <wrl/client.h>

namespace rsg_streaming::terrain_lod
{
constexpr float world_min = -5000.f;
constexpr float world_max = 5000.f;
constexpr float far_clip = 12000.f;
constexpr UINT width = 960;
constexpr UINT height = 540;
constexpr size_t dimension = 25;
constexpr size_t patch_count = dimension * dimension;
constexpr unsigned upload_limit = 3;

enum Tier : unsigned { far_tier, mid_tier, near_tier, tier_count };
enum class ChunkDistance : unsigned { low, normal, high };

struct Vertex
{
	float x, y, z;
	float r, g, b, tier;
};

struct FrameDraw
{
	std::array<unsigned, tier_count> patches{};
	std::array<unsigned, tier_count> triangles{};
	unsigned calls = 0;
};

struct Activity
{
	std::array<unsigned, tier_count> resident{};
	std::array<unsigned, tier_count> peak_resident{};
	std::array<unsigned, tier_count> uploaded{};
	std::array<unsigned, tier_count> retired{};
	unsigned promotions = 0, demotions = 0;
	unsigned max_uploads_in_frame = 0, pending = 0;
	size_t geometry_bytes = 0, peak_geometry_bytes = 0;
};

class Terrain
{
	using Buffer = Microsoft::WRL::ComPtr<ID3D11Buffer>;
	struct Pattern
	{
		struct Point { unsigned x, z; };
		std::vector<Point> points;
		std::vector<UINT> indices;
	};

	struct Patch
	{
		DirectX::BoundingBox bounds{};
		std::array<Buffer, tier_count> vertices;
		Tier display = far_tier;
	};

	std::vector<float> samples_;
	std::array<Patch, patch_count> patches_;
	std::array<Pattern, tier_count> patterns_;
	std::array<Buffer, tier_count> indices_;
	Buffer far_vertices_;
	Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> atlas_;
	Microsoft::WRL::ComPtr<ID3D11SamplerState> atlas_sampler_;
	std::vector<Vertex> scratch_;
	Activity activity_{};
	size_t byte_cap_ = 0;
	ChunkDistance chunk_distance_ = ChunkDistance::normal;
	ChunkDistance applied_chunk_distance_ = ChunkDistance::normal;

	static Pattern make_pattern(unsigned step);
	float sample(unsigned x, unsigned z) const;
	void append_vertices(unsigned patch, Tier tier, std::vector<Vertex>& destination) const;

public:
	bool initialize(ID3D11Device& device, const char* path, std::ofstream& log);
	bool load_atlas(ID3D11Device& device, ID3D11DeviceContext& context, const char* path, std::ofstream& log);
	float ground(float x, float z) const;
	bool update(ID3D11Device& device, float x, float z, std::ofstream& log);
	Tier tier_at(float x, float z) const;
	FrameDraw draw(ID3D11DeviceContext& context, const DirectX::BoundingFrustum& frustum) const;
	void release();
	void set_chunk_distance(ChunkDistance distance);
	ChunkDistance chunk_distance() const { return chunk_distance_; }
	const Activity& activity() const { return activity_; }
	size_t geometry_byte_cap() const { return byte_cap_; }
};

extern const char shaders[];
}
