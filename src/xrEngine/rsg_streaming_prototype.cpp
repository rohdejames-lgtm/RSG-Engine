#include "stdafx.h"
#include "rsg_streaming_prototype.h"
#include "rsg_streaming_policy.h"
#include "rsg_cform_index.h"
#include "../xrCore/engine_name.h"

#ifndef DEDICATED_SERVER
#include "rsg_portable_terrain.h"
#include "rsg_portable_paged_lod_route.h"
#include "rsg_portable_world_route.h"
#include "rsg_portable_ne_pair_check.h"
#include "rsg_streaming_terrain_lod.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <directxcollision.h>
#include <directxmath.h>
#include <dxgi1_4.h>
#include <psapi.h>
#include <shellapi.h>
#include "rsg_wm14_wall_intact_native_probe.h"
#include <wrl/client.h>
#include "../Layers/xrRender/rsg_geometry_upload.h"
#include "../Layers/xrRender/rsg_static_sources.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <limits>
#include <memory>
#include <numeric>
#include <sstream>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d3dcompiler.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "shell32.lib")

namespace rsg_streaming
{
namespace
{
using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;
using namespace DirectX;

constexpr wchar_t window_class[] = L"RsgStreamingPrototype";
#define RSG_WIDEN_LITERAL_IMPL(value) L ## value
#define RSG_WIDEN_LITERAL(value) RSG_WIDEN_LITERAL_IMPL(value)
constexpr wchar_t window_title[] = L"RSG " RSG_WIDEN_LITERAL(XRAY_MT_VERSION) L" Streaming Prototype";
#undef RSG_WIDEN_LITERAL
#undef RSG_WIDEN_LITERAL_IMPL
constexpr StreamingDistances distances{24.0, 45.0, 0.9};
constexpr StreamingDistances movement_sweep{0.0, 0.0, 1.0};
constexpr size_t scalable_parent_count = 17;
constexpr unsigned chunks_per_parent = 4;
constexpr size_t scalable_chunk_count = scalable_parent_count * chunks_per_parent;
constexpr double chunk_edge = 64.0;
constexpr unsigned resident_slots = 12;
constexpr size_t outlands_max_file_bytes = 512 * 1024;
constexpr u32 outlands_max_elements = 8192;
constexpr size_t outlands_gpu_bytes = 2 * 1024 * 1024;
constexpr size_t outlands_cdb_bytes = 4 * 1024 * 1024;
constexpr size_t outlands_pending_cdb_bytes = 1024 * 1024;
constexpr double max_coordinate = 65536.0;
constexpr unsigned max_load_attempts = 2;
constexpr auto retry_delay = std::chrono::seconds(1);
constexpr float eye_height = 1.7f;
constexpr float walk_speed = 8.f;
constexpr float flight_speed = 55.f;
constexpr float scalable_flight_speed = 100.f;
constexpr double slow_frame_ms = 40.0;
constexpr unsigned slow_frame_log_limit = 16;

struct Color
{
	float r, g, b;
};

struct Vertex
{
	Fvector p;
	Color color;
};

struct Ground
{
	float min_x, max_x, min_z, max_z, height;
};

struct RegionSpec
{
	std::string name;
	std::string filename;
	RegionRect bounds;
	Color color;
	std::string parent;
	bool source_geometry = false;
	Fvector probe{};
	rsg_cform_index::Index* indexed_collision = nullptr;
};

struct PreparedRegion
{
	xr_vector<Vertex> mesh;
	std::unique_ptr<CDB::MODEL> collision;
	size_t source_bytes = 0;
	size_t cdb_bytes = 0;
	uint64_t indexed_candidates = 0;
};

// Fixture IO runs off the render thread. The main thread publishes and
// retires both native representations between draw submissions.
enum class Residency { absent, loading, resident, failed };

struct Region
{
	explicit Region(RegionSpec spec) : spec(std::move(spec)) {}

	const RegionSpec spec;
	Residency state = Residency::absent;
	std::atomic_bool prepared{false};
	const char* prep_failure = nullptr;
	double prepare_ms = 0;
	std::unique_ptr<PreparedRegion> payload;
	unsigned attempts = 0;
	Clock::time_point requested{};
	Clock::time_point attached_at{};
	Clock::time_point retry_after{};
	bool submitted = false;
	bool presented = false;
	bool budget_reported = false;
	unsigned last_draw_frame = 0;
	unsigned last_attach_frame = 0;
	size_t cdb_bytes = 0;
	ComPtr<ID3D11Buffer> vertices;
	UINT vertex_count = 0;
	std::unique_ptr<CDB::MODEL> collision;
};

struct FixtureMap
{
	std::vector<std::unique_ptr<Region>> regions;
	RegionRect extent{};
	size_t parent_count = 2;
	float start_x = -96.f;
	float start_z = 0.f;
};

struct Graphics
{
	ComPtr<IDXGISwapChain> swap_chain;
	ComPtr<ID3D11Device> device;
	ComPtr<ID3D11DeviceContext> context;
	ComPtr<ID3D11RenderTargetView> target;
	ComPtr<ID3D11DepthStencilView> depth;
	ComPtr<ID3D11VertexShader> vertex_shader;
	ComPtr<ID3D11PixelShader> pixel_shader;
	ComPtr<ID3D11InputLayout> input_layout;
	ComPtr<ID3D11Buffer> view_projection;
	ComPtr<ID3D11RasterizerState> rasterizer;
};

template <typename... Args>
void record(std::ofstream& log, const char* event, const Args&... args)
{
	log << event;
	((log << ' ' << args), ...);
	log << std::endl;
}

constexpr char shaders[] = R"(
cbuffer Camera : register(b0) { row_major float4x4 view_projection; };
struct Output { float4 position : SV_POSITION; float3 color : COLOR; };
Output vertex(float3 position : POSITION, float3 color : COLOR)
{
    Output result;
    result.position = mul(float4(position, 1), view_projection);
    result.color = color;
    return result;
}
float4 pixel(Output input) : SV_TARGET { return float4(input.color, 1); }
)";

bool configure_pipeline(Graphics& gfx, std::ofstream& log, UINT width, UINT height, bool terrain = false, bool atlas = false)
{
	const auto check = [&log](HRESULT result, const char* step)
	{
		if (FAILED(result))
			record(log, "graphics_failed", step, result);
		return SUCCEEDED(result);
	};
	ComPtr<ID3DBlob> vs, ps;
	const char* source = terrain ? terrain_lod::shaders : shaders;
	const size_t source_size = std::strlen(source);
	if (!check(D3DCompile(source, source_size, nullptr, nullptr, nullptr, "vertex", "vs_5_0", 0, 0,
		vs.GetAddressOf(), nullptr), "compile_vertex") ||
		!check(D3DCompile(source, source_size, nullptr, nullptr, nullptr, atlas ? "pixel_atlas" : "pixel", "ps_5_0", 0, 0,
		ps.GetAddressOf(), nullptr), "compile_pixel"))
		return false;

	const D3D11_INPUT_ELEMENT_DESC elements[] = {
		{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(Vertex, p), D3D11_INPUT_PER_VERTEX_DATA, 0},
		{"COLOR", 0, terrain ? DXGI_FORMAT_R32G32B32A32_FLOAT : DXGI_FORMAT_R32G32B32_FLOAT, 0,
			terrain ? offsetof(terrain_lod::Vertex, r) : offsetof(Vertex, color), D3D11_INPUT_PER_VERTEX_DATA, 0},
	};
	if (!check(gfx.device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr,
		gfx.vertex_shader.GetAddressOf()), "vertex_shader") ||
		!check(gfx.device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr,
		gfx.pixel_shader.GetAddressOf()), "pixel_shader") ||
		!check(gfx.device->CreateInputLayout(elements, std::size(elements), vs->GetBufferPointer(),
		vs->GetBufferSize(), gfx.input_layout.GetAddressOf()), "input_layout"))
		return false;

	D3D11_BUFFER_DESC constants{};
	constants.ByteWidth = sizeof(XMFLOAT4X4);
	constants.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	if (!check(gfx.device->CreateBuffer(&constants, nullptr, gfx.view_projection.GetAddressOf()), "camera_buffer"))
		return false;

	D3D11_RASTERIZER_DESC raster{};
	raster.FillMode = D3D11_FILL_SOLID;
	raster.CullMode = D3D11_CULL_NONE;
	raster.DepthClipEnable = TRUE;
	if (!check(gfx.device->CreateRasterizerState(&raster, gfx.rasterizer.GetAddressOf()), "rasterizer"))
		return false;

	const D3D11_VIEWPORT viewport{0, 0, float(width), float(height), 0, 1};
	gfx.context->RSSetViewports(1, &viewport);
	gfx.context->RSSetState(gfx.rasterizer.Get());
	gfx.context->OMSetRenderTargets(1, gfx.target.GetAddressOf(), gfx.depth.Get());
	gfx.context->VSSetShader(gfx.vertex_shader.Get(), nullptr, 0);
	gfx.context->VSSetConstantBuffers(0, 1, gfx.view_projection.GetAddressOf());
	gfx.context->PSSetShader(gfx.pixel_shader.Get(), nullptr, 0);
	gfx.context->IASetInputLayout(gfx.input_layout.Get());
	gfx.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	return true;
}

bool create_graphics(HWND window, Graphics& gfx, std::ofstream& log, bool terrain = false, bool atlas = false)
{
	RECT client{};
	GetClientRect(window, &client);
	DXGI_SWAP_CHAIN_DESC swap{};
	swap.BufferCount = 2;
	swap.BufferDesc.Width = client.right;
	swap.BufferDesc.Height = client.bottom;
	swap.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	swap.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
	swap.OutputWindow = window;
	swap.SampleDesc.Count = 1;
	swap.Windowed = TRUE;
	swap.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

	constexpr D3D_FEATURE_LEVEL requested = D3D_FEATURE_LEVEL_11_0;
	const auto check = [&log](HRESULT result, const char* step)
	{
		if (FAILED(result))
			record(log, "graphics_failed", step, result);
		return SUCCEEDED(result);
	};
	if (gfx.device)
	{
		ComPtr<IDXGIDevice> dxgi_device;
		ComPtr<IDXGIAdapter> adapter;
		ComPtr<IDXGIFactory> adapter_factory;
		if (!check(gfx.device.As(&dxgi_device), "swap_chain_dxgi_device") ||
			!check(dxgi_device->GetAdapter(adapter.GetAddressOf()), "swap_chain_adapter") ||
			!check(adapter->GetParent(IID_PPV_ARGS(adapter_factory.GetAddressOf())), "swap_chain_factory") ||
			!check(adapter_factory->CreateSwapChain(gfx.device.Get(), &swap, gfx.swap_chain.GetAddressOf()), "swap_chain"))
			return false;
	}
	else if (!check(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, &requested, 1,
		D3D11_SDK_VERSION, &swap, gfx.swap_chain.GetAddressOf(), gfx.device.GetAddressOf(), nullptr,
		gfx.context.GetAddressOf()), "device"))
		return false;

	ComPtr<IDXGIFactory> factory;
	if (!check(gfx.swap_chain->GetParent(IID_PPV_ARGS(factory.GetAddressOf())), "factory") ||
		!check(factory->MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER), "window_association"))
		return false;

	ComPtr<ID3D11Texture2D> back_buffer;
	if (!check(gfx.swap_chain->GetBuffer(0, IID_PPV_ARGS(back_buffer.GetAddressOf())), "back_buffer") ||
		!check(gfx.device->CreateRenderTargetView(back_buffer.Get(), nullptr, gfx.target.GetAddressOf()), "target"))
		return false;

	D3D11_TEXTURE2D_DESC depth_desc{};
	depth_desc.Width = swap.BufferDesc.Width;
	depth_desc.Height = swap.BufferDesc.Height;
	depth_desc.MipLevels = 1;
	depth_desc.ArraySize = 1;
	depth_desc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
	depth_desc.SampleDesc.Count = 1;
	depth_desc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
	ComPtr<ID3D11Texture2D> depth_texture;
	if (!check(gfx.device->CreateTexture2D(&depth_desc, nullptr, depth_texture.GetAddressOf()), "depth_texture") ||
		!check(gfx.device->CreateDepthStencilView(depth_texture.Get(), nullptr, gfx.depth.GetAddressOf()), "depth_view"))
		return false;

	return configure_pipeline(gfx, log, client.right, client.bottom, terrain, atlas);
}

bool read_bounded_text(const char* path, size_t limit, std::string& text)
{
	const DWORD attrs = GetFileAttributesA(path);
	if (attrs == INVALID_FILE_ATTRIBUTES || attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
		return false;

	std::ifstream file(path, std::ios::binary | std::ios::ate);
	const std::streamoff size = file.tellg();
	if (size <= 0 || size > static_cast<std::streamoff>(limit))
		return false;

	text.resize(static_cast<size_t>(size));
	file.seekg(0);
	return bool(file.read(text.data(), static_cast<std::streamsize>(size))) && file.peek() == EOF;
}

bool has_coordinate(double coordinate)
{
	return std::isfinite(coordinate) && std::abs(coordinate) <= max_coordinate;
}

bool valid_chunk_span(RegionBounds bounds, double edge)
{
	return has_coordinate(bounds.min) && has_coordinate(bounds.max) && bounds.max - bounds.min == edge;
}

bool inside(RegionRect bounds, double x, double z)
{
	return x > bounds.x.min && x < bounds.x.max && z > bounds.z.min && z < bounds.z.max;
}

bool valid_region_id(const std::string& id, size_t max_size = 24)
{
	return !id.empty() && id.size() <= max_size && std::all_of(id.begin(), id.end(), [](char ch)
	{
		return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
	});
}

bool overlaps(RegionRect a, RegionRect b)
{
	return a.x.min < b.x.max && b.x.min < a.x.max && a.z.min < b.z.max && b.z.min < a.z.max;
}

void expand_extent(RegionRect& extent, RegionRect bounds)
{
	extent.x.min = std::min(extent.x.min, bounds.x.min);
	extent.x.max = std::max(extent.x.max, bounds.x.max);
	extent.z.min = std::min(extent.z.min, bounds.z.min);
	extent.z.max = std::max(extent.z.max, bounds.z.max);
}

enum class FixtureSize { standard, tiny, timed };

bool load_map(FixtureMap& map, bool scalable, std::ofstream& log, FixtureSize size = FixtureSize::standard)
{
	if (!scalable)
	{
		map.regions.push_back(std::make_unique<Region>(
			RegionSpec{"west", "regions/west.rsg", {{-128, 0}, {-36, 36}}, {0.19f, 0.40f, 0.37f}, "west"}));
		map.regions.push_back(std::make_unique<Region>(
			RegionSpec{"east", "regions/east.rsg", {{0, 128}, {-36, 36}}, {0.49f, 0.33f, 0.19f}, "east"}));
	}
	else
	{
		const bool tiny = size != FixtureSize::standard;
		const bool timed = size == FixtureSize::timed;
		const char* manifest = timed ? "regions/gpu-timed16.rsg" : tiny ? "regions/gpu16.rsg" : "regions/chunks17.rsg";
		const size_t chunk_count = timed ? 12 : tiny ? 4 : scalable_chunk_count;
		const size_t parent_count = timed ? 6 : tiny ? 2 : scalable_parent_count;
		const unsigned parent_chunks = tiny ? 2 : chunks_per_parent;
		const double edge = tiny ? 16.0 : chunk_edge;
		constexpr Color colors[] = {
			{0.19f, 0.40f, 0.37f}, {0.49f, 0.33f, 0.19f}, {0.26f, 0.34f, 0.46f}, {0.44f, 0.27f, 0.31f},
		};
		std::string text;
		if (!read_bounded_text(manifest, 16384, text))
		{
			record(log, "manifest_failed", manifest, "missing_or_invalid_file");
			return false;
		}
		std::istringstream input(text);
		std::string magic, start;
		if (!(input >> magic >> start >> map.start_x >> map.start_z) || magic != "RSG_STREAMING_CHUNKS_V1" ||
			start != "start" || !has_coordinate(map.start_x) || !has_coordinate(map.start_z))
		{
			record(log, "manifest_failed", manifest, "invalid_header_or_start");
			return false;
		}

		struct Parent
		{
			std::string id;
			RegionRect bounds;
			unsigned chunks;
		};
		std::vector<Parent> parents;
		for (size_t index = 0; index < chunk_count; ++index)
		{
			RegionSpec spec{};
			double height = 0;
			if (!(input >> spec.parent >> spec.name >> spec.bounds.x.min >> spec.bounds.x.max >>
				spec.bounds.z.min >> spec.bounds.z.max >> height) ||
				!valid_region_id(spec.parent) || !valid_region_id(spec.name) || !valid_chunk_span(spec.bounds.x, edge) ||
				!valid_chunk_span(spec.bounds.z, edge) || height != 0 ||
				std::any_of(map.regions.begin(), map.regions.end(), [&spec](const auto& region)
				{
					return region->spec.name == spec.name || overlaps(region->spec.bounds, spec.bounds);
				}))
			{
				record(log, "manifest_failed", manifest, "invalid_chunk", index + 1, spec.parent, spec.name);
				return false;
			}
			auto parent = std::find_if(parents.begin(), parents.end(), [&spec](const Parent& entry)
			{
				return entry.id == spec.parent;
			});
			if (parent == parents.end())
			{
				parents.push_back({spec.parent, spec.bounds, 1});
				parent = std::prev(parents.end());
			}
			else
			{
				++parent->chunks;
				expand_extent(parent->bounds, spec.bounds);
			}
			spec.filename = "regions/" + spec.name + ".rsg";
			spec.color = colors[std::distance(parents.begin(), parent) % std::size(colors)];
			map.regions.push_back(std::make_unique<Region>(std::move(spec)));
		}
		input >> std::ws;
		if (!input.eof() || parents.size() != parent_count)
		{
			record(log, "manifest_failed", manifest, "unexpected_chunk_or_parent_count", chunk_count, parent_count);
			return false;
		}
		for (const auto& parent : parents)
			if (parent.chunks != parent_chunks || parent.bounds.x.max - parent.bounds.x.min != 2 * edge ||
				parent.bounds.z.max - parent.bounds.z.min != (tiny ? edge : 2 * edge))
			{
				record(log, "manifest_failed", manifest, "invalid_parent_tile", parent.id);
				return false;
			}
		map.parent_count = parents.size();
	}

	bool start_inside = false;
	map.extent = map.regions.front()->spec.bounds;
	for (const auto& region : map.regions)
	{
		const auto bounds = region->spec.bounds;
		start_inside |= inside(bounds, map.start_x, map.start_z);
		expand_extent(map.extent, bounds);
	}
	if (!start_inside)
		record(log, "manifest_failed", "start_outside_regions", map.start_x, map.start_z);
	return start_inside;
}

bool read_ground(const RegionSpec& spec, Ground& ground)
{
	std::string text;
	if (!read_bounded_text(spec.filename.c_str(), 512, text))
		return false;

	std::istringstream input(text);
	std::string magic;
	double min_x, max_x, min_z, max_z, height;
	if (!(input >> magic >> min_x >> max_x >> min_z >> max_z >> height))
		return false;
	input >> std::ws;
	if (!input.eof() || magic != "RSG_REGION_V1" || min_x != spec.bounds.x.min || max_x != spec.bounds.x.max ||
		min_z != spec.bounds.z.min || max_z != spec.bounds.z.max || height != 0)
		return false;

	ground = {float(min_x), float(max_x), float(min_z), float(max_z), float(height)};
	return true;
}

bool load_outlands_map(FixtureMap& map, std::ofstream& log, bool x06 = false)
{
	const char* filename = x06 ? "regions/outlands-x06.rsg" : "regions/outlands-seam.rsg";
	const size_t tiles = x06 ? 2 : 4;
	std::string text;
	if (!read_bounded_text(filename, 8192, text))
	{
		record(log, "outlands_manifest_failed", filename, "missing_or_oversized");
		return false;
	}
	std::istringstream input(text);
	std::string magic, start;
	if (!(input >> magic >> start >> map.start_x >> map.start_z) || magic != "RSG_OUTLANDS_CHUNKS_V1" ||
		start != "start" || !has_coordinate(map.start_x) || !has_coordinate(map.start_z))
	{
		record(log, "outlands_manifest_failed", filename, "invalid_header");
		return false;
	}
	for (size_t row = 0; row < tiles; ++row)
	{
		RegionSpec spec{};
		constexpr double edge = 16.0;
		if (!(input >> spec.parent >> spec.name >> spec.bounds.x.min >> spec.bounds.x.max >>
			spec.bounds.z.min >> spec.bounds.z.max >> spec.probe.x >> spec.probe.y >> spec.probe.z) ||
			!valid_region_id(spec.parent) || !valid_region_id(spec.name, x06 ? 40 : 24) || !valid_chunk_span(spec.bounds.x, edge) ||
			!valid_chunk_span(spec.bounds.z, edge) || !inside(spec.bounds, spec.probe.x, spec.probe.z) ||
			!has_coordinate(spec.probe.y) ||
			std::any_of(map.regions.begin(), map.regions.end(), [&spec](const auto& holder)
			{
				return holder->spec.name == spec.name || overlaps(holder->spec.bounds, spec.bounds);
			}))
		{
			record(log, "outlands_manifest_failed", filename, "invalid_tile", row + 1);
			return false;
		}
		spec.filename = "regions/" + spec.name + ".cfrm";
		spec.source_geometry = true;
		spec.color = {0.18f + 0.12f * float(row), 0.52f, 0.37f};
		map.regions.push_back(std::make_unique<Region>(std::move(spec)));
	}
	input >> std::ws;
	if (!input.eof())
	{
		record(log, "outlands_manifest_failed", filename, "unexpected_tile_count", tiles);
		return false;
	}
	std::sort(map.regions.begin(), map.regions.end(), [x06](const auto& a, const auto& b)
	{
		return x06 ? a->spec.bounds.z.min < b->spec.bounds.z.min : a->spec.bounds.x.min < b->spec.bounds.x.min;
	});
	map.extent = map.regions.front()->spec.bounds;
	for (size_t i = 1; i < map.regions.size(); ++i)
	{
		const auto previous = map.regions[i - 1]->spec.bounds;
		const auto current = map.regions[i]->spec.bounds;
		const auto along = [x06](RegionRect bounds) { return x06 ? bounds.z : bounds.x; };
		const auto across = [x06](RegionRect bounds) { return x06 ? bounds.x : bounds.z; };
		if (along(current).min != along(previous).max || across(current).min != across(previous).min ||
			across(current).max != across(previous).max)
		{
			record(log, "outlands_manifest_failed", filename, "expected_adjacent_tiles", x06 ? "z" : "x");
			return false;
		}
		expand_extent(map.extent, current);
	}
	if (!inside(map.regions.front()->spec.bounds, map.start_x, map.start_z))
	{
		record(log, "outlands_manifest_failed", filename, "start_outside_first_tile");
		return false;
	}
	return true;
}

bool ray_ground(CDB::COLLIDER& collider, const CDB::MODEL& model, float x, float z, float& y,
	float start_y = 200.f, float range = 201.f)
{
	const Fvector origin{x, start_y, z};
	const Fvector down{0.f, -1.f, 0.f};
	collider.ray_options(CDB::OPT_ONLYNEAREST);
	collider.ray_query(&model, origin, down, range);
	if (!collider.r_count())
		return false;
	y = origin.y - collider.r_begin()->range;
	return true;
}

std::unique_ptr<PreparedRegion> prepare_outlands(const RegionSpec& spec, const char*& failure)
{
	constexpr size_t header_bytes = 16;
	std::string data;
	if (!read_bounded_text(spec.filename.c_str(), outlands_max_file_bytes, data))
	{
		failure = "missing_or_oversized_cform_chunk";
		return nullptr;
	}
	failure = "invalid_cform_chunk";
	if (data.size() < header_bytes || data.compare(0, 8, "RSGCFM01") != 0)
		return nullptr;
	size_t offset = 8;
	const auto read = [&data, &offset](auto& value)
	{
		std::memcpy(&value, data.data() + offset, sizeof(value));
		offset += sizeof(value);
	};
	u32 vertices = 0, triangles = 0;
	read(vertices);
	read(triangles);
	if (vertices < 4 || triangles < 2 || vertices > outlands_max_elements || triangles > outlands_max_elements ||
		data.size() != header_bytes + size_t(vertices) * 12 + size_t(triangles) * 16)
		return nullptr;

	xr_vector<Fvector> positions(vertices);
	xr_vector<CDB::TRI> faces(triangles);
	const auto bounds = spec.bounds;
	for (auto& point : positions)
	{
		read(point.x);
		read(point.y);
		read(point.z);
		if (!has_coordinate(point.x) || !has_coordinate(point.y) || !has_coordinate(point.z) ||
			point.x < bounds.x.min - 0.01 || point.x > bounds.x.max + 0.01 ||
			point.z < bounds.z.min - 0.01 || point.z > bounds.z.max + 0.01)
			return nullptr;
	}
	for (auto& face : faces)
	{
		for (u32& index : face.verts)
		{
			read(index);
			if (index >= vertices)
				return nullptr;
		}
		read(face.dummy);
		Fvector edge_a, edge_b, normal;
		edge_a.sub(positions[face.verts[1]], positions[face.verts[0]]);
		edge_b.sub(positions[face.verts[2]], positions[face.verts[0]]);
		normal.crossproduct(edge_a, edge_b);
		if (normal.square_magnitude() <= 1e-12f)
			return nullptr;
	}

	auto payload = std::make_unique<PreparedRegion>();
	payload->source_bytes = data.size();
	payload->collision = std::make_unique<CDB::MODEL>();
	payload->collision->build(positions.data(), int(vertices), faces.data(), int(triangles));
	payload->cdb_bytes = payload->collision->memory();
	CDB::COLLIDER collider;
	float y = 0;
	if (!payload->cdb_bytes || payload->cdb_bytes > outlands_pending_cdb_bytes ||
		!ray_ground(collider, *payload->collision, spec.probe.x, spec.probe.z,
		y, spec.probe.y + 0.25f, 0.5f) || std::abs(y - spec.probe.y) > 0.04f)
	{
		failure = "real_cform_probe_mismatch";
		return nullptr;
	}
	payload->mesh.reserve(size_t(triangles) * 3);
	for (const auto& face : faces)
		for (const auto index : face.verts)
			payload->mesh.push_back({positions[index], spec.color});
	failure = nullptr;
	return payload;
}

std::unique_ptr<PreparedRegion> prepare_indexed_collision(const RegionSpec& spec, const char*& failure)
{
	const auto& bounds = spec.bounds;
	auto found = spec.indexed_collision->query({bounds.x.min, bounds.z.min, bounds.x.max, bounds.z.max},
		65536, outlands_max_elements / 3);
	if (found.status != rsg_cform_index::Status::ok)
	{
		using rsg_cform_index::Status;
		switch (found.status)
		{
		case Status::candidate_limit: failure = "indexed_cform_candidate_limit"; break;
		case Status::result_limit: failure = "indexed_cform_result_limit"; break;
		case Status::invalid_format: failure = "indexed_cform_invalid_format"; break;
		case Status::io_error: failure = "indexed_cform_io_error"; break;
		default: failure = "indexed_cform_invalid_request"; break;
		}
		return nullptr;
	}
	if (found.triangles.size() < 2)
	{
		failure = "indexed_cform_empty_query";
		return nullptr;
	}

	xr_vector<Fvector> positions;
	xr_vector<CDB::TRI> faces;
	positions.reserve(found.triangles.size() * 3);
	faces.reserve(found.triangles.size());
	for (const auto& original : found.triangles)
	{
		Fvector points[3];
		for (size_t i = 0; i < std::size(points); ++i)
		{
			const auto& point = original.points[i];
			if (!has_coordinate(point.x) || !has_coordinate(point.y) || !has_coordinate(point.z))
			{
				failure = "indexed_cform_invalid_vertex";
				return nullptr;
			}
			points[i].set(float(point.x), float(point.y), float(point.z));
		}
		Fvector edge_a, edge_b, normal;
		edge_a.sub(points[1], points[0]);
		edge_b.sub(points[2], points[0]);
		normal.crossproduct(edge_a, edge_b);
		if (normal.square_magnitude() <= 1e-12f)
			continue;

		CDB::TRI face{};
		face.dummy = original.metadata;
		for (size_t i = 0; i < std::size(points); ++i)
		{
			face.verts[i] = static_cast<u32>(positions.size());
			positions.push_back(points[i]);
		}
		faces.push_back(face);
	}
	if (faces.size() < 2)
	{
		failure = "indexed_cform_empty_mesh";
		return nullptr;
	}

	auto payload = std::make_unique<PreparedRegion>();
	payload->indexed_candidates = found.candidates;
	payload->collision = std::make_unique<CDB::MODEL>();
	payload->collision->build(positions.data(), int(positions.size()), faces.data(), int(faces.size()));
	payload->cdb_bytes = payload->collision->memory();

	CDB::COLLIDER collider;
	float top = 0;
	if (!payload->cdb_bytes || payload->cdb_bytes > outlands_pending_cdb_bytes ||
		!ray_ground(collider, *payload->collision, spec.probe.x, spec.probe.z, top, 256.f, 512.f))
	{
		failure = "indexed_cform_ground_or_budget";
		return nullptr;
	}
	payload->mesh.reserve(positions.size());
	for (const auto& point : positions)
		payload->mesh.push_back({point, spec.color});
	failure = nullptr;
	return payload;
}

std::unique_ptr<PreparedRegion> prepare_region(const RegionSpec& spec, const char*& failure)
{
	if (spec.indexed_collision)
		return prepare_indexed_collision(spec, failure);
	if (spec.source_geometry)
		return prepare_outlands(spec, failure);
	Ground ground{};
	if (!read_ground(spec, ground))
	{
		failure = "missing_or_invalid_fixture";
		return nullptr;
	}

	Fvector corners[] = {
		{ground.min_x, ground.height, ground.min_z},
		{ground.min_x, ground.height, ground.max_z},
		{ground.max_x, ground.height, ground.max_z},
		{ground.max_x, ground.height, ground.min_z},
	};
	CDB::TRI collision_tris[] = {{{0, 1, 2}, {0}}, {{0, 2, 3}, {0}}};
	auto payload = std::make_unique<PreparedRegion>();
	payload->collision = std::make_unique<CDB::MODEL>();
	payload->collision->build(corners, std::size(corners), collision_tris, std::size(collision_tris));
	CDB::COLLIDER collider;
	float y = 0.f;
	if (!ray_ground(collider, *payload->collision, (ground.min_x + ground.max_x) * 0.5f,
		(ground.min_z + ground.max_z) * 0.5f, y))
	{
		failure = "collision_prepare_failed";
		return nullptr;
	}

	auto& mesh = payload->mesh;
	for (const auto& tri : collision_tris)
		for (const auto index : tri.verts)
			mesh.push_back({corners[index], spec.color});

	const auto stripe = [&mesh, &ground](float min_x, float max_x, float min_z, float max_z, Color color)
	{
		const float height = ground.height + 0.02f;
		const Fvector a{min_x, height, min_z}, b{min_x, height, max_z};
		const Fvector c{max_x, height, max_z}, d{max_x, height, min_z};
		mesh.insert(mesh.end(), {{a, color}, {b, color}, {c, color}, {a, color}, {c, color}, {d, color}});
	};
	constexpr Color grid{0.39f, 0.47f, 0.45f};
	constexpr Color edge{0.98f, 0.80f, 0.34f};
	for (float x = ground.min_x + 8.f; x < ground.max_x; x += 8.f)
		stripe(x, std::min(x + 0.08f, ground.max_x), ground.min_z, ground.max_z, grid);
	for (float z = ground.min_z + 8.f; z < ground.max_z; z += 8.f)
		stripe(ground.min_x, ground.max_x, z, std::min(z + 0.08f, ground.max_z), grid);
	stripe(ground.min_x + 0.20f, ground.min_x + 0.28f, ground.min_z, ground.max_z, edge);
	stripe(ground.max_x - 0.28f, ground.max_x - 0.20f, ground.min_z, ground.max_z, edge);
	stripe(ground.min_x + 0.28f, ground.max_x - 0.28f, ground.min_z + 0.20f, ground.min_z + 0.28f, edge);
	stripe(ground.min_x + 0.28f, ground.max_x - 0.28f, ground.max_z - 0.28f, ground.max_z - 0.20f, edge);
	return payload;
}

bool attach(Region& region, Graphics& gfx)
{
	const auto& mesh = region.payload->mesh;
	D3D11_BUFFER_DESC desc{};
	desc.ByteWidth = static_cast<UINT>(mesh.size() * sizeof(Vertex));
	desc.Usage = D3D11_USAGE_IMMUTABLE;
	desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
	const D3D11_SUBRESOURCE_DATA data{mesh.data(), 0, 0};
	if (FAILED(gfx.device->CreateBuffer(&desc, &data, region.vertices.GetAddressOf())))
		return false;

	region.vertex_count = static_cast<UINT>(mesh.size());
	region.cdb_bytes = region.payload->cdb_bytes;
	region.collision = std::move(region.payload->collision);
	region.submitted = false;
	region.presented = false;
	region.last_draw_frame = 0;
	return true;
}

double elapsed_ms(Clock::time_point since)
{
	return std::chrono::duration<double, std::milli>(Clock::now() - since).count();
}

void retire(Region& region, std::ofstream& log, unsigned frame, const Fvector& at, const char* reason)
{
	const auto start = Clock::now();
	const auto previous_gpu = region.vertex_count * sizeof(Vertex);
	const auto previous_cdb = region.cdb_bytes;
	region.vertices.Reset();
	region.collision.reset();
	region.vertex_count = 0;
	region.cdb_bytes = 0;
	region.state = Residency::absent;
	region.attempts = 0;
	record(log, "retire", region.spec.name, "parent", region.spec.parent, "frame", frame, "x", at.x, "z", at.z, "reason", reason,
		"render_resident", int(bool(region.vertices)), "collision_resident", int(bool(region.collision)),
		"prior_app_vertex_bytes", previous_gpu, "prior_app_cdb_bytes", previous_cdb, "release_wall_ms", elapsed_ms(start));
}

double distance_squared(RegionRect bounds, const Fvector& at)
{
	const double dx = at.x - std::clamp(double(at.x), bounds.x.min, bounds.x.max);
	const double dz = at.z - std::clamp(double(at.z), bounds.z.min, bounds.z.max);
	return dx * dx + dz * dz;
}

struct Rank
{
	bool direct;
	bool wanted;
	bool view_only;
	double fraction;
	double distance;
};

Rank request_rank(RegionRect bounds, const Fvector& at, float vx, float vz,
	StreamingDistances range = distances, Fvector look = {}, bool resident = false)
{
	const auto direct = approach_region(bounds, at.x, at.z, vx, vz, false, {0.0, 0.0, range.lookahead_seconds});
	const auto nearby = approach_region(bounds, at.x, at.z, vx, vz, resident, range);
	Approach forward{false, 1.0};
	if (look.x != 0 || look.z != 0)
	{
		const float distance = resident ? 88.f : 80.f;
		forward = approach_region(bounds, at.x, at.z, look.x * distance, look.z * distance, resident,
			{10.0, 16.0, 1.0});
	}
	return {direct.wanted, nearby.wanted || forward.wanted, !nearby.wanted && forward.wanted,
		direct.wanted ? direct.first_fraction : nearby.wanted ? nearby.first_fraction : forward.first_fraction,
		distance_squared(bounds, at)};
}

bool higher_priority(Rank a, Rank b)
{
	if (a.direct != b.direct)
		return a.direct;
	if (a.wanted != b.wanted)
		return a.wanted;
	if (a.view_only != b.view_only)
		return !a.view_only;
	return a.fraction < b.fraction || (a.fraction == b.fraction && a.distance < b.distance);
}

struct SlotState
{
	unsigned used = 0;
	size_t vertex_bytes = 0;
	size_t cdb_bytes = 0;
	Region* victim = nullptr;
	Rank victim_rank{};

	bool admits(Rank candidate) const
	{
		return used < resident_slots || (used == resident_slots && victim && higher_priority(candidate, victim_rank));
	}

	bool fits_outlands(size_t new_gpu, size_t new_cdb, const Region* releasing = nullptr) const
	{
		const size_t freed_gpu = releasing ? releasing->vertex_count * sizeof(Vertex) : 0;
		const size_t freed_cdb = releasing ? releasing->cdb_bytes : 0;
		return vertex_bytes - freed_gpu + new_gpu <= outlands_gpu_bytes &&
			cdb_bytes - freed_cdb + new_cdb <= outlands_cdb_bytes;
	}
};

SlotState inspect_slots(const FixtureMap& map, const Fvector& at, float vx, float vz,
	StreamingDistances range = distances, Fvector look = {})
{
	SlotState slots;
	for (const auto& region : map.regions)
	{
		if (region->state != Residency::resident)
			continue;
		++slots.used;
		slots.vertex_bytes += region->vertex_count * sizeof(Vertex);
		slots.cdb_bytes += region->cdb_bytes;
		const Rank rank = request_rank(region->spec.bounds, at, vx, vz, range, look);
		if (rank.direct)
			continue; // Protect current footprint and the full swept path.
		if (!slots.victim || higher_priority(slots.victim_rank, rank))
		{
			slots.victim = region.get();
			slots.victim_rank = rank;
		}
	}
	return slots;
}

struct StreamState
{
	explicit StreamState(StreamingDistances requested_distances = distances) : range(requested_distances) {}
	const StreamingDistances range;
	xr_task_group worker;
	Region* pending = nullptr;
	unsigned peak_resident = 0;
	size_t peak_vertex_bytes = 0;
	size_t peak_cdb_bytes = 0;
	size_t source_bytes_read = 0;
	unsigned source_prepares = 0;
	unsigned source_attaches = 0;
	unsigned peak_pending = 0;
	unsigned budget_deferrals = 0;
	unsigned clear_retirements = 0;

	void report_budget(Region& region, std::ofstream& log, unsigned frame, const SlotState& slots)
	{
		if (!region.budget_reported)
		{
			region.budget_reported = true;
			++budget_deferrals;
			record(log, "budget_deferred", region.spec.name, "parent", region.spec.parent, "frame", frame,
				"resident_slots_used", slots.used, "resident_slot_limit", resident_slots,
				"app_vertex_bytes", slots.vertex_bytes, "app_cdb_bytes", slots.cdb_bytes);
		}
	}

	bool commit_ready(const FixtureMap& map, Graphics& gfx, std::ofstream& log, unsigned frame, const Fvector& at,
		float vx, float vz, Fvector look)
	{
		if (!pending || !pending->prepared.load(std::memory_order_acquire))
			return false;

		worker.wait();
		Region& region = *pending;
		pending = nullptr;
		const Rank rank = request_rank(region.spec.bounds, at, vx, vz, range, look);
		const SlotState slots = inspect_slots(map, at, vx, vz, range, look);
		const auto* payload = region.payload.get();
		const size_t new_gpu = payload ? payload->mesh.size() * sizeof(Vertex) : 0;
		const size_t new_cdb = payload ? payload->cdb_bytes : 0;
		const bool needs_eviction = slots.used == resident_slots ||
			(region.spec.source_geometry && !slots.fits_outlands(new_gpu, new_cdb));
		const bool can_evict = slots.victim && higher_priority(rank, slots.victim_rank) &&
			(!region.spec.source_geometry || slots.fits_outlands(new_gpu, new_cdb, slots.victim));
		if (payload && region.spec.source_geometry)
			source_bytes_read += payload->source_bytes;
		bool retired = false;
		if (!rank.wanted)
		{
			region.state = Residency::absent;
			region.attempts = 0;
			record(log, "discard", region.spec.name, "frame", frame, "x", at.x, "z", at.z, "reason", "no_longer_wanted");
		}
		else if (payload && needs_eviction && !can_evict)
		{
			region.state = Residency::absent;
			region.attempts = 0;
			report_budget(region, log, frame, slots);
		}
		else
		{
			size_t retired_bytes = 0;
			size_t retired_cdb = 0;
			if (payload && needs_eviction)
			{
				retired_bytes = slots.victim->vertex_count * sizeof(Vertex);
				retired_cdb = slots.victim->cdb_bytes;
				retire(*slots.victim, log, frame, at, "slot_budget");
				retired = true;
			}
			const auto attach_start = Clock::now();
			if (!payload || !attach(region, gfx))
			{
				region.state = Residency::failed;
				region.retry_after = Clock::now() + retry_delay;
				record(log, "load_failed", region.spec.name, "parent", region.spec.parent, "frame", frame, "attempt", region.attempts,
					"retry", int(region.attempts < max_load_attempts), region.spec.filename,
					region.prep_failure ? region.prep_failure : "gpu_attach_failed");
			}
			else
			{
				region.state = Residency::resident;
				region.last_attach_frame = frame;
				region.attached_at = Clock::now();
				source_attaches += region.spec.source_geometry;
				record(log, "attach", region.spec.name, "parent", region.spec.parent, "frame", frame, "x", at.x, "z", at.z,
					"ms", elapsed_ms(region.requested), "prepare_ms", region.prepare_ms, "gpu_attach_wall_ms", elapsed_ms(attach_start),
					"render_vertices", region.vertex_count, "collision_triangles", region.collision->get_tris_count(),
					"collision_center_hit", 1, "resident_slots_used", slots.used + unsigned(!retired),
					"app_vertex_bytes", slots.vertex_bytes - retired_bytes + new_gpu,
					"app_cdb_bytes", slots.cdb_bytes - retired_cdb + new_cdb, "source_bytes", payload->source_bytes,
					"indexed_candidates", payload->indexed_candidates);
			}
		}
		region.payload.reset();
		return retired;
	}

	void update(const FixtureMap& map, Graphics& gfx, std::ofstream& log, unsigned frame, const Fvector& at,
		float vx, float vz, Fvector look = {})
	{
		// A single CPU job and a single upload/retire per frame bound fixture work.
		const bool retired = commit_ready(map, gfx, log, frame, at, vx, vz, look);
		const SlotState slots = inspect_slots(map, at, vx, vz, range, look);
		Region* next = nullptr;
		Region* to_retire = nullptr;
		Rank next_rank{};
		double furthest = 0;
		const auto now = Clock::now();
		for (const auto& item : map.regions)
		{
			Region& region = *item;
			const bool resident = region.state == Residency::resident;
			const Rank rank = request_rank(region.spec.bounds, at, vx, vz, range, look, resident);
			if (!rank.wanted)
				region.budget_reported = false;
			if (!rank.wanted && region.state == Residency::failed)
			{
				region.state = Residency::absent;
				region.attempts = 0;
			}

			if (resident)
			{
				const auto distance = distance_squared(region.spec.bounds, at);
				if (!rank.wanted && (!to_retire || distance > furthest))
				{
					to_retire = &region;
					furthest = distance;
				}
			}
			const bool can_request = region.state == Residency::absent ||
				(region.state == Residency::failed && region.attempts < max_load_attempts && now >= region.retry_after);
			if (pending || !rank.wanted || !can_request)
				continue;

			constexpr size_t pending_vertex_bytes = outlands_max_elements * 3 * sizeof(Vertex);
			const bool reserves_bytes = !region.spec.source_geometry ||
				slots.fits_outlands(pending_vertex_bytes, outlands_pending_cdb_bytes) ||
				(slots.victim && higher_priority(rank, slots.victim_rank) &&
					slots.fits_outlands(pending_vertex_bytes, outlands_pending_cdb_bytes, slots.victim));
			if (!slots.admits(rank) || !reserves_bytes)
			{
				report_budget(region, log, frame, slots);
				continue;
			}
			region.budget_reported = false;
			if (!next || higher_priority(rank, next_rank))
			{
				next = &region;
				next_rank = rank;
			}
		}
		peak_resident = std::max(peak_resident, slots.used);
		peak_vertex_bytes = std::max(peak_vertex_bytes, slots.vertex_bytes);
		peak_cdb_bytes = std::max(peak_cdb_bytes, slots.cdb_bytes);
		if (to_retire && !retired)
		{
			retire(*to_retire, log, frame, at, "out_of_range");
			++clear_retirements;
		}
		if (!next)
			return;

		pending = next;
		source_prepares += next->spec.source_geometry;
		peak_pending = 1;
		next->state = Residency::loading;
		next->requested = now;
		next->prepared.store(false, std::memory_order_relaxed);
		record(log, "request", next->spec.name, "parent", next->spec.parent, "frame", frame, "x", at.x, "z", at.z, "vx", vx, "vz", vz,
			"priority", next_rank.direct ? "movement" : next_rank.view_only ? "camera" : "nearby",
			"attempt", ++next->attempts, next->spec.filename);
		worker.run([next]()
		{
			const auto start = Clock::now();
			next->prep_failure = nullptr;
			next->payload = prepare_region(next->spec, next->prep_failure);
			next->prepare_ms = elapsed_ms(start);
			next->prepared.store(true, std::memory_order_release);
		});
	}

	void shutdown(const FixtureMap& map, std::ofstream& log, unsigned frame, const Fvector& at)
	{
		if (pending)
		{
			worker.wait();
			pending->payload.reset();
			record(log, "discard", pending->spec.name, "frame", frame, "x", at.x, "z", at.z, "reason", "shutdown");
			pending = nullptr;
		}
		for (const auto& region : map.regions)
			if (region->state == Residency::resident)
				retire(*region, log, frame, at, "shutdown");
	}
};

const Region* unready_on_path(const FixtureMap& map, const Fvector& at, float x, float z)
{
	if (at.x == x && at.z == z)
		return nullptr;
	const Region* blocked = nullptr;
	double first = 1.0;
	const double dx = double(x) - at.x;
	const double dz = double(z) - at.z;
	for (const auto& region : map.regions)
	{
		if (region->state == Residency::resident)
			continue;

		const auto bounds = region->spec.bounds;
		const auto enter = approach_region(bounds, at.x, at.z, dx, dz, false, movement_sweep);
		if (!enter.wanted || (blocked && enter.first_fraction >= first))
			continue;

		// Sweep back for the exit fraction. A single point of contact lets
		// the camera retreat. Continued travel on a shared seam requires
		// readiness on both sides.
		const auto reverse = approach_region(bounds, x, z, -dx, -dz, false, movement_sweep);
		const double exit = 1.0 - reverse.first_fraction;
		if (reverse.wanted && exit > enter.first_fraction)
		{
			blocked = region.get();
			first = enter.first_fraction;
		}
	}
	return blocked;
}

const Region* region_at(const FixtureMap& map, float x, float z)
{
	for (const auto& region : map.regions)
		if (inside(region->spec.bounds, x, z))
			return region.get();
	return nullptr;
}

bool within_view(const Region& region, const BoundingFrustum& view)
{
	const auto bounds = region.spec.bounds;
	const BoundingBox ground(
		{float((bounds.x.min + bounds.x.max) * 0.5), 0.01f, float((bounds.z.min + bounds.z.max) * 0.5)},
		{float((bounds.x.max - bounds.x.min) * 0.5), 0.01f, float((bounds.z.max - bounds.z.min) * 0.5)});
	return view.Intersects(ground);
}

bool down(int key)
{
	return (GetAsyncKeyState(key) & 0x8000) != 0;
}

struct Camera
{
	explicit Camera(const FixtureMap& map) : position{map.start_x, eye_height, map.start_z} {}

	Fvector position;
	float yaw = 0.f;
	float pitch = -0.16f;
	bool flying = false;
	bool flight_key = false;
	bool probe_key = false;

	bool ground_at(const FixtureMap& map, CDB::COLLIDER& collider, float x, float z, float& y) const
	{
		for (const auto& region : map.regions)
		{
			if (!region->collision)
				continue;
			const auto bounds = region->spec.bounds;
			if (region->spec.source_geometry && (x < bounds.x.min || x > bounds.x.max || z < bounds.z.min || z > bounds.z.max))
				continue;
			const bool hit = region->spec.source_geometry
				? ray_ground(collider, *region->collision, x, z, y, position.y - eye_height + 0.3f, 0.6f)
				: ray_ground(collider, *region->collision, x, z, y);
			if (hit)
				return true;
		}
		return false;
	}
};

struct MovementStep
{
	float x, z, ground;
	const Region* unready;
	bool allowed;
};

MovementStep evaluate_movement_to(const FixtureMap& map, const Camera& camera, CDB::COLLIDER& collider,
	float x, float z)
{
	const auto bounds = map.extent;
	MovementStep step{};
	step.x = std::clamp(x, float(bounds.x.min) + 0.05f, float(bounds.x.max) - 0.05f);
	step.z = std::clamp(z, float(bounds.z.min) + 0.05f, float(bounds.z.max) - 0.05f);
	step.unready = unready_on_path(map, camera.position, step.x, step.z);
	step.allowed = !step.unready && (camera.flying || camera.ground_at(map, collider, step.x, step.z, step.ground));
	return step;
}

MovementStep evaluate_movement(const FixtureMap& map, const Camera& camera, CDB::COLLIDER& collider,
	float vx, float vz, float dt)
{
	return evaluate_movement_to(map, camera, collider, camera.position.x + vx * dt, camera.position.z + vz * dt);
}

LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
	if (message == WM_DESTROY)
	{
		PostQuitMessage(0);
		return 0;
	}
	return DefWindowProcW(window, message, wparam, lparam);
}

const wchar_t* residency_label(Residency state)
{
	switch (state)
	{
	case Residency::resident: return L"resident";
	case Residency::loading: return L"loading";
	case Residency::failed: return L"failed";
	default: return L"absent";
	}
}
}

PrototypeMode requested_mode(PortablePaths& paths)
{
	int count = 0;
	auto arguments = CommandLineToArgvW(GetCommandLineW(), &count);
	if (!arguments)
		return PrototypeMode::none;
	for (int i = 1; i < count; ++i)
	{
		const bool crossing = std::wcscmp(arguments[i], rsg::wm14_wall_intact::diagnostic::crossing_flag) == 0;
		if (!crossing && std::wcscmp(arguments[i], rsg::wm14_wall_intact::diagnostic::flag) != 0)
			continue;
		paths = {};
		if (i == 1 && (count == 3 || count == 4))
		{
			paths[0] = arguments[2];
			if (count == 4)
				paths[1] = arguments[3];
		}
		LocalFree(arguments);
		return crossing ? PrototypeMode::wm14_open_crossing_collision_check : PrototypeMode::wm14_wall_intact_collision_check;
	}
	for (int i = 1; i < count; ++i)
	{
		if (std::wcscmp(arguments[i], portable_ne_pair_check::flag) != 0)
			continue;
		paths = {};
		if (portable_lod_route::valid_paths(i, count, arguments, 2))
			std::copy_n(arguments + 2, 2, paths.begin());
		LocalFree(arguments);
		return PrototypeMode::portable_ne_pair_check;
	}
	for (int i = 1; i < count; ++i)
	{
		const bool world = std::wcscmp(arguments[i], portable_world_route::flag) == 0;
		const bool paged = std::wcscmp(arguments[i], portable_paged_lod_route::flag) == 0;
		if (!world && !paged && std::wcscmp(arguments[i], portable_lod_route::flag) != 0)
			continue;
		paths = {};
		const int path_count = world ? static_cast<int>(paths.size()) : 2;
		if (portable_lod_route::valid_paths(i, count, arguments, path_count))
			std::copy_n(arguments + 2, path_count, paths.begin());
		LocalFree(arguments);
		if (world)
			return PrototypeMode::portable_world_lod_check;
		return paged ? PrototypeMode::portable_paged_lod_check : PrototypeMode::portable_lod_check;
	}
	bool requested = false;
	bool scalable = false;
	bool offline = false;
	bool gpu = false;
	bool gpu_timed = false;
	bool outlands = false;
	bool visual = false;
	bool pair = false;
	bool full_collision = false;
	bool matched_walk = false;
	bool junction = false;
	bool junction_bench = false;
	bool terrain = false;
	bool terrain_3080_ti = false;
	bool outlands_connected_3080_ti = false;
	bool terrain_bench = false;
	bool terrain_distance_check = false;
	for (int i = 1; i < count; ++i)
	{
		const bool portable_collision = wcscmp(arguments[i], L"-rsg_streaming_portable_collision_check") == 0;
		if (portable_collision || wcscmp(arguments[i], L"-rsg_streaming_portable_terrain_check") == 0)
		{
			paths = {};
			if (i == 1 && count == 3 && arguments[2][0] != L'-')
				paths[0] = arguments[2];
			LocalFree(arguments);
			return portable_collision ? PrototypeMode::portable_collision_check : PrototypeMode::portable_terrain_check;
		}
		requested |= wcscmp(arguments[i], L"-rsg_streaming_prototype") == 0;
		scalable |= wcscmp(arguments[i], L"-rsg_streaming_17") == 0;
		offline |= wcscmp(arguments[i], L"-rsg_streaming_check") == 0;
		gpu |= wcscmp(arguments[i], L"-rsg_streaming_gpu_check") == 0;
		gpu_timed |= wcscmp(arguments[i], L"-rsg_streaming_gpu_timed_check") == 0;
		outlands |= wcscmp(arguments[i], L"-rsg_streaming_outlands_check") == 0;
		visual |= wcscmp(arguments[i], L"-rsg_streaming_visual_check") == 0;
		pair |= wcscmp(arguments[i], L"-rsg_streaming_pair_check") == 0;
		full_collision |= wcscmp(arguments[i], L"-rsg_streaming_full_collision_check") == 0;
		matched_walk |= wcscmp(arguments[i], L"-rsg_streaming_matched_walk_check") == 0;
		junction |= wcscmp(arguments[i], L"-rsg_streaming_junction_check") == 0;
		junction_bench |= wcscmp(arguments[i], L"-rsg_streaming_junction_bench") == 0;
		terrain |= wcscmp(arguments[i], L"-rsg_streaming_terrain_lod") == 0;
		terrain_3080_ti |= wcscmp(arguments[i], L"-rsg_streaming_terrain_lod_3080_ti") == 0;
		outlands_connected_3080_ti |= wcscmp(arguments[i], L"-rsg_streaming_outlands_connected_3080_ti") == 0;
		terrain_bench |= wcscmp(arguments[i], L"-rsg_streaming_terrain_lod_bench") == 0;
		terrain_distance_check |= wcscmp(arguments[i], L"-rsg_streaming_terrain_lod_distance_check") == 0;
	}
	LocalFree(arguments);
	if (terrain_distance_check)
		return PrototypeMode::terrain_lod_distance_check;
	if (terrain_bench)
		return PrototypeMode::terrain_lod_bench;
	if (outlands_connected_3080_ti)
		return PrototypeMode::outlands_connected_3080_ti;
	if (terrain)
		return PrototypeMode::terrain_lod;
	if (junction_bench)
		return PrototypeMode::junction_bench;
	if (junction)
		return PrototypeMode::junction_check;
	if (matched_walk)
		return PrototypeMode::matched_walk_check;
	if (full_collision)
		return PrototypeMode::full_collision_check;
	if (pair)
		return PrototypeMode::pair_check;
	if (visual)
		return PrototypeMode::visual_check;
	if (outlands)
		return PrototypeMode::outlands_check;
	if (gpu_timed)
		return PrototypeMode::gpu_timed_check;
	if (gpu)
		return PrototypeMode::gpu_check;
	if (offline)
		return PrototypeMode::offline_check;
	if (terrain_3080_ti)
		return PrototypeMode::terrain_lod_3080_ti;
	if (requested)
		return scalable ? PrototypeMode::seventeen_regions : PrototypeMode::two_regions;
	return PrototypeMode::none;
}

namespace
{
constexpr UINT gpu_check_extent = 32;
struct GpuCheckAdapter
{
	const wchar_t* name;
	const char* ambiguous;
	const char* not_found;
};

constexpr GpuCheckAdapter rtx_3080{L"NVIDIA GeForce RTX 3080", "ambiguous_rtx_3080", "rtx_3080_not_found"};
constexpr GpuCheckAdapter rtx_3080_ti{L"NVIDIA GeForce RTX 3080 Ti", "ambiguous_rtx_3080_ti", "rtx_3080_ti_not_found"};

bool is_gpu_check_adapter(const DXGI_ADAPTER_DESC1& desc, const GpuCheckAdapter& target)
{
	return desc.VendorId == 0x10de && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) &&
		std::wcscmp(desc.Description, target.name) == 0;
}

bool create_check_device(Graphics& gfx, std::ofstream& log, ComPtr<IDXGIAdapter3>* verified_budget_adapter = nullptr,
	const GpuCheckAdapter& target = rtx_3080)
{
	const auto check = [&log](HRESULT hr, const char* step)
	{
		if (FAILED(hr))
			record(log, "gpu_check_failed", step, hr);
		return SUCCEEDED(hr);
	};
	ComPtr<IDXGIFactory1> factory;
	if (!check(CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf())), "create_factory"))
		return false;

	ComPtr<IDXGIAdapter1> chosen;
	DXGI_ADAPTER_DESC1 chosen_desc{};
	for (UINT i = 0; ; ++i)
	{
		ComPtr<IDXGIAdapter1> adapter;
		const HRESULT enumerated = factory->EnumAdapters1(i, adapter.GetAddressOf());
		if (enumerated == DXGI_ERROR_NOT_FOUND)
			break;
		DXGI_ADAPTER_DESC1 desc{};
		if (!check(enumerated, "enumerate_adapter") || !check(adapter->GetDesc1(&desc), "adapter_desc"))
			return false;
		if (!is_gpu_check_adapter(desc, target))
			continue;
		if (chosen)
		{
			record(log, "gpu_check_failed", target.ambiguous);
			return false;
		}
		chosen = adapter;
		chosen_desc = desc;
	}
	if (!chosen)
	{
		record(log, "gpu_check_failed", target.not_found);
		return false;
	}

	constexpr D3D_FEATURE_LEVEL requested = D3D_FEATURE_LEVEL_11_0;
	if (!check(D3D11CreateDevice(chosen.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, &requested, 1,
		D3D11_SDK_VERSION, gfx.device.GetAddressOf(), nullptr, gfx.context.GetAddressOf()), "create_selected_device"))
		return false;
	ComPtr<IDXGIDevice> dxgi;
	ComPtr<IDXGIAdapter> actual;
	ComPtr<IDXGIAdapter1> actual1;
	DXGI_ADAPTER_DESC1 actual_desc{};
	if (!check(gfx.device.As(&dxgi), "query_dxgi_device") ||
		!check(dxgi->GetAdapter(actual.GetAddressOf()), "query_actual_adapter") ||
		!check(actual.As(&actual1), "query_actual_adapter1") ||
		!check(actual1->GetDesc1(&actual_desc), "actual_adapter_desc"))
		return false;
	if (!is_gpu_check_adapter(actual_desc, target) || actual_desc.AdapterLuid.LowPart != chosen_desc.AdapterLuid.LowPart ||
		actual_desc.AdapterLuid.HighPart != chosen_desc.AdapterLuid.HighPart)
	{
		record(log, "gpu_check_failed", "adapter_identity_mismatch");
		return false;
	}
	char actual_name[sizeof(actual_desc.Description)]{};
	if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, actual_desc.Description, -1,
		actual_name, static_cast<int>(sizeof(actual_name)), nullptr, nullptr))
	{
		record(log, "gpu_check_failed", "adapter_name_encoding", GetLastError());
		return false;
	}
	record(log, "gpu_adapter_verified", "name", actual_name,
		"vendor_id", actual_desc.VendorId, "device_id", actual_desc.DeviceId,
		"luid_high", actual_desc.AdapterLuid.HighPart, "luid_low", actual_desc.AdapterLuid.LowPart);
	return !verified_budget_adapter ||
		check(actual1.As(verified_budget_adapter), "query_verified_adapter_video_memory");
}

struct SampleTimer
{
	ComPtr<ID3D11Query> disjoint, begin, end;

	bool create(ID3D11Device& device)
	{
		const D3D11_QUERY_DESC frequency{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
		const D3D11_QUERY_DESC tick{D3D11_QUERY_TIMESTAMP, 0};
		return SUCCEEDED(device.CreateQuery(&frequency, disjoint.GetAddressOf())) &&
			SUCCEEDED(device.CreateQuery(&tick, begin.GetAddressOf())) &&
			SUCCEEDED(device.CreateQuery(&tick, end.GetAddressOf()));
	}

	double milliseconds(ID3D11DeviceContext& context, Clock::time_point deadline) const
	{
		do
		{
			D3D11_QUERY_DATA_TIMESTAMP_DISJOINT interval{};
			const auto ready = context.GetData(disjoint.Get(), &interval, sizeof(interval), D3D11_ASYNC_GETDATA_DONOTFLUSH);
			if (ready == S_OK)
			{
				UINT64 first = 0, last = 0;
				if (!interval.Disjoint && interval.Frequency &&
					context.GetData(begin.Get(), &first, sizeof(first), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK &&
					context.GetData(end.Get(), &last, sizeof(last), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK && last >= first)
					return double(last - first) * 1000.0 / double(interval.Frequency);
				break;
			}
			if (FAILED(ready))
				break;
			Sleep(1);
		} while (Clock::now() < deadline);
		return -1;
	}
};

void begin_offscreen_sample(Graphics& gfx, float x, float y, float z)
{
	const auto view = XMMatrixLookToLH(XMVectorSet(x, y, z, 1), XMVectorSet(0, -1, 0, 0), XMVectorSet(0, 0, 1, 0));
	const auto projection = XMMatrixOrthographicLH(4.f, 4.f, 0.1f, 10.f);
	XMFLOAT4X4 view_projection;
	XMStoreFloat4x4(&view_projection, XMMatrixMultiply(view, projection));
	gfx.context->UpdateSubresource(gfx.view_projection.Get(), 0, nullptr, &view_projection, 0, 0);
}

void clear_offscreen_sample(Graphics& gfx)
{
	constexpr float clear[]{0, 0, 0, 1};
	gfx.context->ClearRenderTargetView(gfx.target.Get(), clear);
}

void draw_offscreen_chunk(Graphics& gfx, const Region& chunk)
{
	constexpr UINT stride = sizeof(Vertex), offset = 0;
	ID3D11Buffer* vertex_buffer = chunk.vertices.Get();
	gfx.context->IASetVertexBuffers(0, 1, &vertex_buffer, &stride, &offset);
	gfx.context->Draw(chunk.vertex_count, 0);
}

struct OffscreenPixel
{
	UINT x, y;
	std::array<unsigned char, 4> rgba{};

	bool matches(Color color) const
	{
		const auto channel = [](int observed, float expected) { return std::abs(observed - int(std::lround(expected * 255))) <= 2; };
		return channel(rgba[0], color.r) && channel(rgba[1], color.g) && channel(rgba[2], color.b) && rgba[3] == 255;
	}
};

bool read_offscreen_sample(Graphics& gfx, ID3D11Texture2D& target, ID3D11Texture2D& readback,
	std::ofstream& log, OffscreenPixel* pixels, size_t count, Clock::time_point deadline, UINT& row_pitch)
{
	constexpr UINT stride = sizeof(Vertex), offset = 0;
	ID3D11Buffer* vertex_buffer = nullptr;
	gfx.context->IASetVertexBuffers(0, 1, &vertex_buffer, &stride, &offset);
	gfx.context->OMSetRenderTargets(0, nullptr, nullptr);
	gfx.context->CopyResource(&readback, &target);
	gfx.context->Flush();

	D3D11_MAPPED_SUBRESOURCE mapped{};
	HRESULT status;
	do
	{
		status = gfx.context->Map(&readback, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
		if (status != DXGI_ERROR_WAS_STILL_DRAWING)
			break;
		Sleep(1);
	} while (Clock::now() < deadline);
	if (FAILED(status))
	{
		gfx.context->OMSetRenderTargets(1, gfx.target.GetAddressOf(), nullptr);
		record(log, "gpu_check_failed", "readback_map", status);
		return false;
	}

	row_pitch = mapped.RowPitch;
	for (size_t i = 0; i < count; ++i)
	{
		const auto* pixel = static_cast<const unsigned char*>(mapped.pData) + pixels[i].y * row_pitch + pixels[i].x * 4;
		std::copy_n(pixel, 4, pixels[i].rgba.begin());
	}
	gfx.context->Unmap(&readback, 0);
	gfx.context->OMSetRenderTargets(1, gfx.target.GetAddressOf(), nullptr);
	return true;
}

bool check_offscreen_pixels(Graphics& gfx, const Region& chunk, ID3D11Texture2D& target,
	ID3D11Texture2D& readback, std::ofstream& log, SampleTimer* timer = nullptr, const float* measured_y = nullptr)
{
	const auto sample_start = Clock::now();
	const bool real = chunk.spec.source_geometry;
	const float x = real ? chunk.spec.probe.x : float(chunk.spec.bounds.x.min + 4.0);
	const float y = measured_y ? *measured_y + 5.f : real ? chunk.spec.probe.y + 5.f : 5.f;
	const float z = real ? chunk.spec.probe.z : float(chunk.spec.bounds.z.min + 4.0);
	begin_offscreen_sample(gfx, x, y, z);
	if (timer)
	{
		gfx.context->Begin(timer->disjoint.Get());
		gfx.context->End(timer->begin.Get());
	}
	clear_offscreen_sample(gfx);
	draw_offscreen_chunk(gfx, chunk);
	if (timer)
	{
		gfx.context->End(timer->end.Get());
		gfx.context->End(timer->disjoint.Get());
	}
	constexpr UINT mid = gpu_check_extent / 2;
	OffscreenPixel pixel{mid, mid};
	UINT row_pitch = 0;
	const auto deadline = Clock::now() + std::chrono::seconds(1);
	if (!read_offscreen_sample(gfx, target, readback, log, &pixel, 1, deadline, row_pitch))
		return false;
	const bool verified = pixel.matches(chunk.spec.color);
	if (timer)
	{
		const double gpu_ms = timer->milliseconds(*gfx.context.Get(), deadline);
		record(log, "gpu_timed_sample", chunk.spec.name, "gpu_draw_ms", gpu_ms,
			"sample_elapsed_ms", elapsed_ms(sample_start), "pixels_verified", int(verified));
	}
	record(log, "gpu_readback", chunk.spec.name, "rgba", +pixel.rgba[0], +pixel.rgba[1], +pixel.rgba[2], +pixel.rgba[3], "row_pitch_bytes", row_pitch,
		verified ? "pass" : "fail");
	return verified;
}

bool create_gpu_targets(Graphics& gfx, ComPtr<ID3D11Texture2D>& target,
	ComPtr<ID3D11Texture2D>& readback, std::ofstream& log)
{
	D3D11_TEXTURE2D_DESC desc{};
	desc.Width = gpu_check_extent;
	desc.Height = gpu_check_extent;
	desc.MipLevels = 1;
	desc.ArraySize = 1;
	desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	desc.SampleDesc.Count = 1;
	desc.BindFlags = D3D11_BIND_RENDER_TARGET;
	HRESULT status = gfx.device->CreateTexture2D(&desc, nullptr, target.GetAddressOf());
	if (SUCCEEDED(status))
		status = gfx.device->CreateRenderTargetView(target.Get(), nullptr, gfx.target.GetAddressOf());
	desc.Usage = D3D11_USAGE_STAGING;
	desc.BindFlags = 0;
	desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	if (SUCCEEDED(status))
		status = gfx.device->CreateTexture2D(&desc, nullptr, readback.GetAddressOf());
	if (FAILED(status))
	{
		record(log, "gpu_check_failed", "offscreen_targets", status);
		return false;
	}
	return configure_pipeline(gfx, log, gpu_check_extent, gpu_check_extent);
}

int run_gpu_check(std::ofstream& log)
{
	record(log, "gpu_check_start", "version", XRAY_MT_VERSION, "target_width", gpu_check_extent,
		"target_height", gpu_check_extent, "logical_bytes_per_texture", gpu_check_extent * gpu_check_extent * 4,
		"interactive", 0);
	Graphics gfx;
	if (!create_check_device(gfx, log))
		return 2;

	FixtureMap map;
	if (!load_map(map, true, log, FixtureSize::tiny))
		return 2;

	ComPtr<ID3D11Texture2D> target, readback;
	if (!create_gpu_targets(gfx, target, readback, log))
		return 2;

	StreamState stream({1.0, 4.0, 0.25});
	CDB::COLLIDER collider;
	constexpr float route[]{-24, -8, 8, 24, 8, -8, -24};
	const Region* previous = nullptr;
	Fvector at{};
	unsigned frame = 0;
	unsigned successful = 0;
	for (size_t step = 0; step < std::size(route); ++step)
	{
		at.set(route[step], 0, 0);
		const Region* chunk = region_at(map, at.x, at.z);
		if (!chunk || chunk == previous || chunk->state == Residency::resident)
		{
			record(log, "gpu_check_failed", "route_expected_distinct_absent_chunk", "step", step + 1);
			break;
		}

		const float vx = step < 4 ? 8.f : -8.f;
		const auto deadline = Clock::now() + std::chrono::seconds(1);
		do
		{
			stream.update(map, gfx, log, ++frame, at, vx, 0);
			if (chunk->state == Residency::resident || chunk->state == Residency::failed)
				break;
			Sleep(1);
		} while (Clock::now() < deadline);

		float y = 0;
		if (chunk->state != Residency::resident || (previous && (previous->state != Residency::absent ||
			previous->vertices || previous->collision)) || !ray_ground(collider, *chunk->collision, at.x, at.z, y))
		{
			record(log, "gpu_check_failed", "route_residency_or_collision", chunk->spec.name, "step", step + 1);
			break;
		}
		if (!check_offscreen_pixels(gfx, *chunk, *target.Get(), *readback.Get(), log))
			break;
		++successful;
		previous = chunk;
		record(log, "gpu_route_step", step + 1, chunk->spec.name, "direction", vx > 0 ? "east" : "west",
			"prior_retired", int(step > 0), "collision_hit", 1);
	}
	gfx.context->ClearState();
	stream.shutdown(map, log, frame, at);
	record(log, "gpu_check_stop", "steps_passed", successful, "expected", std::size(route),
		"peak_app_vertex_bytes", stream.peak_vertex_bytes, "peak_resident", stream.peak_resident);
	return successful == std::size(route) ? 0 : 2;
}

bool wait_outlands_residency(const FixtureMap& map, StreamState& stream, Graphics& gfx, std::ofstream& log,
	const Fvector& at, const Region& first, const Region* second, unsigned& frame)
{
	const auto deadline = Clock::now() + std::chrono::seconds(1);
	do
	{
		stream.update(map, gfx, log, ++frame, at, 0, 0);
		if (first.state == Residency::resident && (!second || second->state == Residency::resident))
			return true;
		if (first.state == Residency::failed || (second && second->state == Residency::failed))
			break;
		Sleep(1);
	} while (Clock::now() < deadline);
	return false;
}

bool sample_outlands_seam(const FixtureMap& map, const Region& west, const Region& east, CDB::COLLIDER& collider,
	std::ofstream& log)
{
	const float seam_x = float(west.spec.bounds.x.max);
	const float z = (west.spec.probe.z + east.spec.probe.z) * 0.5f;
	const float high = std::max(west.spec.probe.y, east.spec.probe.y) + 8.f;
	constexpr float spacing = 0.25f;
	constexpr int samples_each_side = 8;
	double max_height_step = 0;
	unsigned gaps = 0, blocked_steps = 0;
	bool prior_hit = false;
	float prior_y = 0;
	Camera walker(map);
	for (int i = -samples_each_side; i <= samples_each_side; ++i)
	{
		const float x = seam_x + float(i) * spacing;
		float y = 0;
		const bool hit = ray_ground(collider, *west.collision, x, z, y, high, 64.f) ||
			ray_ground(collider, *east.collision, x, z, y, high, 64.f);
		bool step_allowed = false;
		double delta_y = 0;
		if (prior_hit && hit)
		{
			delta_y = double(y) - prior_y;
			max_height_step = std::max(max_height_step, std::abs(delta_y));
			walker.position.set(x - spacing, prior_y + eye_height, z);
			const auto step = evaluate_movement(map, walker, collider, spacing, 0, 1.f);
			step_allowed = step.allowed && std::abs(delta_y) <= 0.30 && std::abs(step.ground - y) <= 0.04;
			blocked_steps += !step_allowed;
		}
		gaps += !hit;
		record(log, "outlands_seam_sample", "x", x, "z", z, "hit", int(hit), "height_y", y,
			"has_pair", int(prior_hit && hit), "delta_y", delta_y, "step_allowed", int(step_allowed));
		prior_hit = hit;
		prior_y = y;
	}
	const bool continuous = gaps == 0 && blocked_steps == 0;
	record(log, "outlands_seam_stop", "west", west.spec.name, "east", east.spec.name, "shared_x", seam_x, "z", z,
		"sample_spacing_m", spacing, "max_step_limit_m", 0.30, "ground_gaps", gaps, "blocked_steps", blocked_steps,
		"max_adjacent_height_delta_m", max_height_step, "walking_line_continuous", int(continuous));
	return continuous;
}

int run_outlands_check(std::ofstream& log)
{
	record(log, "outlands_check_start", "version", XRAY_MT_VERSION, "mode", "cform_debug_surfaces",
		"max_file_bytes", outlands_max_file_bytes, "max_elements", outlands_max_elements,
		"resident_vertex_limit_bytes", outlands_gpu_bytes, "resident_cdb_limit_bytes", outlands_cdb_bytes,
		"pending_cdb_allowance_bytes", outlands_pending_cdb_bytes, "cpu_jobs", 1);
	Graphics gfx;
	if (!create_check_device(gfx, log))
		return 2;
	FixtureMap map;
	if (!load_outlands_map(map, log))
		return 2;
	ComPtr<ID3D11Texture2D> target, readback;
	if (!create_gpu_targets(gfx, target, readback, log))
		return 2;

	StreamState stream({1.0, 4.0, 0.0});
	CDB::COLLIDER collider;
	unsigned frame = 0, positioned = 0;
	Fvector at{};
	const Region* previous = nullptr;
	for (size_t step = 0; step <= map.regions.size(); ++step)
	{
		const auto& chunk = *map.regions[step % map.regions.size()];
		at = chunk.spec.probe;
		const bool began_absent = chunk.state == Residency::absent;
		const bool loaded = wait_outlands_residency(map, stream, gfx, log, at, chunk, nullptr, frame);
		float y = 0;
		const bool hit = loaded && ray_ground(collider, *chunk.collision, at.x, at.z, y, at.y + 0.25f, 0.5f) &&
			std::abs(y - at.y) <= 0.04f;
		const bool prior_released = !previous || (!previous->vertices && !previous->collision);
		const bool pixels = hit && check_offscreen_pixels(gfx, chunk, *target.Get(), *readback.Get(), log);
		record(log, "outlands_positioned", chunk.spec.name, "frame", frame, "started_absent", int(began_absent),
			"real_cdb_probe_hit", int(hit), "height_y", y, "prior_handles_released", int(prior_released),
			"debug_pixels_verified", int(pixels));
		if (!began_absent || !hit || !prior_released || !pixels)
			break;
		++positioned;
		previous = &chunk;
	}

	const bool positioned_ok = positioned == map.regions.size() + 1;
	bool seam_sampled = false, walkable = false;
	if (positioned_ok)
	{
		for (size_t i = 1; i < map.regions.size(); ++i)
		{
			const auto& west = *map.regions[i - 1];
			const auto& east = *map.regions[i];
			if (west.spec.parent == east.spec.parent)
				continue;
			at.set(float(west.spec.bounds.x.max), west.spec.probe.y, (west.spec.probe.z + east.spec.probe.z) * 0.5f);
			if (wait_outlands_residency(map, stream, gfx, log, at, west, &east, frame))
			{
				seam_sampled = true;
				walkable = sample_outlands_seam(map, west, east, collider, log);
			}
			break;
		}
	}
	gfx.context->ClearState();
	stream.shutdown(map, log, frame, at);
	const auto final_slots = inspect_slots(map, at, 0, 0);
	const bool complete = positioned_ok && seam_sampled && final_slots.used == 0 &&
		final_slots.vertex_bytes == 0 && final_slots.cdb_bytes == 0;
	record(log, "outlands_check_stop", "positioned_passes", positioned, "expected", map.regions.size() + 1,
		"seam_sampled", int(seam_sampled), "walking_line_continuous", int(walkable), "stream_verified", int(complete),
		"source_prepares", stream.source_prepares, "source_attaches", stream.source_attaches,
		"decoded_source_bytes", stream.source_bytes_read, "after_clear_retirements", stream.clear_retirements,
		"peak_app_vertex_bytes", stream.peak_vertex_bytes, "peak_app_cdb_bytes", stream.peak_cdb_bytes,
		"final_app_vertex_bytes", final_slots.vertex_bytes, "final_app_cdb_bytes", final_slots.cdb_bytes);
	return complete ? 0 : 2;
}

bool verify_geometry_readback(Graphics& gfx, ID3D11Buffer& source, std::string_view expected, std::ofstream& log)
{
	D3D11_BUFFER_DESC desc{};
	source.GetDesc(&desc);
	if (desc.ByteWidth != expected.size())
		return false;
	desc.Usage = D3D11_USAGE_STAGING;
	desc.BindFlags = 0;
	desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	ComPtr<ID3D11Buffer> staging;
	auto status = gfx.device->CreateBuffer(&desc, nullptr, staging.GetAddressOf());
	if (FAILED(status))
	{
		record(log, "visual_check_failed", "create_readback_buffer", status);
		return false;
	}
	gfx.context->CopyResource(staging.Get(), &source);
	gfx.context->Flush();
	D3D11_MAPPED_SUBRESOURCE mapped{};
	const auto deadline = Clock::now() + std::chrono::seconds(1);
	do
	{
		status = gfx.context->Map(staging.Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
		if (status != DXGI_ERROR_WAS_STILL_DRAWING)
			break;
		Sleep(1);
	} while (Clock::now() < deadline);
	if (FAILED(status))
	{
		record(log, "visual_check_failed", "map_readback_buffer", status);
		return false;
	}
	const bool exact = std::memcmp(expected.data(), mapped.pData, expected.size()) == 0;
	gfx.context->Unmap(staging.Get(), 0);
	return exact;
}

bool check_visual_ranges(std::ofstream& log)
{
	using namespace rsg_geometry;
	constexpr std::uint64_t base = 0x140000000;
	FileWindow window{};
	const bool high_offset = select_window({base, 4096, 32}, 1024, 512, base + 131072, 16384, window) &&
		window.offset == base + 32768 && window.bytes == 16384;
	const bool guards = !select_window({base, 4096, 32}, 4090, 7, base + 131072, 16384, window) &&
		!select_window({base, 4096, 32}, 0, 43, base + 131071, 16384, window) &&
		!select_window({base, 4096, 32}, 0, 8, base + 131072, 255, window) &&
		!select_window({UINT64_MAX - 1, UINT32_MAX, UINT32_MAX}, 2, 1, UINT64_MAX, UINT64_MAX, window);
	constexpr std::uint8_t triangle[]{0, 0, 2, 0, 1, 0};
	const bool indices = valid_local_triangle_indices(triangle, sizeof(triangle), 3) &&
		!valid_local_triangle_indices(triangle, sizeof(triangle), 2) &&
		!valid_local_triangle_indices(triangle, sizeof(triangle) - 1, 3);
	record(log, "visual_range_cases", "high_offset", int(high_offset), "invalid_bounds_guarded", int(guards),
		"local_indices_validated", int(indices));
	return high_offset && guards && indices;
}

int run_visual_check(std::ofstream& log)
{
	constexpr char manifest[] = "regions/visual-x06.rsg";
	constexpr std::size_t byte_budget = 2 * 1024 * 1024;
	record(log, "visual_check_start", "version", XRAY_MT_VERSION, "manifest", manifest, "bytes_per_visual_limit", byte_budget);
	if (!check_visual_ranges(log))
		return 2;
	std::string text;
	if (!read_bounded_text(manifest, 1024, text))
	{
		record(log, "visual_check_failed", "missing_manifest", manifest);
		return 2;
	}
	std::istringstream input(text);
	std::string magic, names[2];
	if (!(input >> magic >> names[0] >> names[1]) || magic != "RSG_VISUAL_RANGES_V1" ||
		!valid_region_id(names[0]) || !valid_region_id(names[1]) || names[0] == names[1])
	{
		record(log, "visual_check_failed", "invalid_manifest", manifest);
		return 2;
	}
	input >> std::ws;
	if (!input.eof())
	{
		record(log, "visual_check_failed", "extra_manifest_data", manifest);
		return 2;
	}
	Graphics gfx;
	if (!create_check_device(gfx, log))
		return 2;
	unsigned verified = 0;
	for (const auto& name : names)
	{
		const auto path = "regions/" + name + ".rsgvis";
		std::string asset;
		rsg_geometry::StaticVisual visual{};
		if (!read_bounded_text(path.c_str(), byte_budget, asset) || !rsg_geometry::read_static_visual(asset, byte_budget, visual))
		{
			record(log, "visual_check_failed", "invalid_static_visual", path);
			return 2;
		}
		rsg_geometry::StaticVisual invalid{};
		if (rsg_geometry::read_static_visual(std::string_view(asset).substr(0, asset.size() - 1), byte_budget, invalid))
		{
			record(log, "visual_check_failed", "accepted_truncated_visual", path);
			return 2;
		}
		rsg_geometry::GpuStaticVisual gpu;
		const auto start = Clock::now();
		const HRESULT created = rsg_geometry::upload_static_visual(*gfx.device.Get(), visual, gpu);
		const double upload_ms = elapsed_ms(start);
		if (FAILED(created))
		{
			record(log, "visual_check_failed", "upload", path, created);
			return 2;
		}
		const bool vb_exact = verify_geometry_readback(gfx, *gpu.vertices.Get(), visual.vertices, log);
		const bool ib_exact = verify_geometry_readback(gfx, *gpu.indices.Get(), visual.indices, log);
		record(log, "visual_check_asset", name, "source_id", visual.source_id, "material", visual.material,
			"count_vertices", visual.vertex_count, "stride", visual.stride, "indices", visual.index_count,
			"declarations", visual.declarations, "world_offset", visual.placement[0], visual.placement[1], visual.placement[2],
			"vertex_bytes", visual.vertices.size(), "index_bytes", visual.indices.size(), "upload_wall_ms", upload_ms,
			"vertex_readback_exact", int(vb_exact), "index_readback_exact", int(ib_exact), "draw_base_vertex", 0,
			"draw_base_index", 0);
		if (!vb_exact || !ib_exact)
			return 2;
		++verified;
	}
	record(log, "visual_check_stop", "verified_assets", verified, "expected", std::size(names), "pipeline", "geometry_upload");
	return 0;
}

struct PairVisualPage
{
	rsg_geometry::GpuStaticVisual geometry;
	ComPtr<ID3D11InputLayout> layout;
	std::array<float, 6> bounds{};
	const char* parent = nullptr;
	u32 id = 0;

	bool upload(Graphics& gfx, const rsg_geometry::StaticVisual& visual, ID3DBlob& shader)
	{
		for (size_t i = 0; i + 8 < visual.declaration.size(); i += 8)
		{
			const auto* el = reinterpret_cast<const unsigned char*>(visual.declaration.data() + i);
			if (el[6] != 0 || el[7] != 0 || (el[4] != 2 && el[4] != 3))
				continue;
			const UINT offset = UINT(el[2]) | (UINT(el[3]) << 8);
			const D3D11_INPUT_ELEMENT_DESC position{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offset,
				D3D11_INPUT_PER_VERTEX_DATA, 0};
			if (FAILED(gfx.device->CreateInputLayout(&position, 1, shader.GetBufferPointer(), shader.GetBufferSize(),
				layout.GetAddressOf())) || FAILED(rsg_geometry::upload_static_visual(*gfx.device.Get(), visual, geometry)))
				return false;
			for (unsigned axis = 0; axis < 3; ++axis)
			{
				bounds[axis] = visual.bounds[axis];
				bounds[axis + 3] = visual.bounds[axis + 3];
			}
			id = visual.source_id;
			return true;
		}
		return false;
	}
};

struct PairDraw
{
	ComPtr<ID3DBlob> vertex_code;
	ComPtr<ID3D11VertexShader> vertex;
	ComPtr<ID3D11PixelShader> pixel;

	bool create(ID3D11Device& device)
	{
		constexpr char code[] = R"(
cbuffer Camera : register(b0) { row_major float4x4 vp; };
float4 vertex(float3 p : POSITION) : SV_POSITION { return mul(float4(p, 1), vp); }
float4 pixel() : SV_TARGET { return float4(0.875, 0.5, 0.25, 1); }
)";
		ComPtr<ID3DBlob> pixel_code;
		return SUCCEEDED(D3DCompile(code, sizeof(code) - 1, nullptr, nullptr, nullptr, "vertex", "vs_5_0", 0, 0,
			vertex_code.GetAddressOf(), nullptr)) &&
			SUCCEEDED(D3DCompile(code, sizeof(code) - 1, nullptr, nullptr, nullptr, "pixel", "ps_5_0", 0, 0,
				pixel_code.GetAddressOf(), nullptr)) &&
			SUCCEEDED(device.CreateVertexShader(vertex_code->GetBufferPointer(), vertex_code->GetBufferSize(), nullptr,
				vertex.GetAddressOf())) &&
			SUCCEEDED(device.CreatePixelShader(pixel_code->GetBufferPointer(), pixel_code->GetBufferSize(), nullptr,
				pixel.GetAddressOf()));
	}

	unsigned draw(Graphics& gfx, const PairVisualPage& page, ID3D11Texture2D& target, ID3D11Texture2D& readback,
		bool overhead) const
	{
		const auto& b = page.bounds;
		const float span = std::max({b[3] - b[0], b[4] - b[1], b[5] - b[2], 1.f});
		const auto center = XMVectorSet((b[0] + b[3]) * 0.5f, (b[1] + b[4]) * 0.5f, (b[2] + b[5]) * 0.5f, 1.f);
		const auto eye = XMVectorAdd(center, XMVectorSet(overhead ? 0.f : span, span * 2.f, overhead ? 0.f : span, 0.f));
		const auto view = XMMatrixLookAtLH(eye, center, XMVectorSet(0, 0, 1, 0));
		const auto projection = XMMatrixOrthographicLH(span * 2.f, span * 2.f, 0.01f, span * 5.f);
		XMFLOAT4X4 vp;
		XMStoreFloat4x4(&vp, XMMatrixMultiply(view, projection));
		gfx.context->UpdateSubresource(gfx.view_projection.Get(), 0, nullptr, &vp, 0, 0);
		gfx.context->OMSetRenderTargets(1, gfx.target.GetAddressOf(), nullptr);
		constexpr float black[]{0, 0, 0, 1};
		gfx.context->ClearRenderTargetView(gfx.target.Get(), black);
		gfx.context->IASetInputLayout(page.layout.Get());
		gfx.context->VSSetShader(vertex.Get(), nullptr, 0);
		gfx.context->PSSetShader(pixel.Get(), nullptr, 0);
		ID3D11Buffer* buffer = page.geometry.vertices.Get();
		const UINT stride = page.geometry.stride, offset = 0;
		gfx.context->IASetVertexBuffers(0, 1, &buffer, &stride, &offset);
		gfx.context->IASetIndexBuffer(page.geometry.indices.Get(), DXGI_FORMAT_R16_UINT, 0);
		gfx.context->DrawIndexed(page.geometry.index_count, 0, 0);
		buffer = nullptr;
		gfx.context->IASetVertexBuffers(0, 1, &buffer, &stride, &offset);
		gfx.context->IASetIndexBuffer(nullptr, DXGI_FORMAT_R16_UINT, 0);
		gfx.context->OMSetRenderTargets(0, nullptr, nullptr);
		gfx.context->CopyResource(&readback, &target);
		gfx.context->Flush();

		D3D11_MAPPED_SUBRESOURCE mapped{};
		const auto deadline = Clock::now() + std::chrono::seconds(1);
		HRESULT status;
		do
		{
			status = gfx.context->Map(&readback, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
			if (status != DXGI_ERROR_WAS_STILL_DRAWING)
				break;
			Sleep(1);
		} while (Clock::now() < deadline);
		if (FAILED(status))
			return 0;
		unsigned colored = 0;
		for (UINT y = 0; y < gpu_check_extent; ++y)
		{
			const auto* row = static_cast<const unsigned char*>(mapped.pData) + y * mapped.RowPitch;
			for (UINT x = 0; x < gpu_check_extent; ++x)
			{
				const auto* p = row + x * 4;
				colored += p[0] >= 222 && p[0] <= 224 && p[1] >= 127 && p[1] <= 129 &&
					p[2] >= 63 && p[2] <= 65 && p[3] == 255;
			}
		}
		gfx.context->Unmap(&readback, 0);
		return colored;
	}
};

struct PairParent
{
	const char* name;
	rsg_geometry::SpatialVisualIndex index;
	rsg_geometry::LevelGeometrySource source;
};

bool page_pair_visual(PairParent& parent, Graphics& gfx, const PairDraw& draw, ID3D11Texture2D& target,
	ID3D11Texture2D& readback, const Fvector& at, PairVisualPage& page, size_t& bytes_read, std::ofstream& log)
{
	const auto matches = parent.index.nearby(at.x, at.z, 40.f, 16);
	record(log, "pair_visual_query", parent.name, "x", at.x, "z", at.z, "candidates", matches.size());
	if (page.parent == parent.name &&
		std::any_of(matches.begin(), matches.end(), [&page](const auto* record) { return record->id == page.id; }))
	{
		const unsigned pixels = draw.draw(gfx, page, target, readback, true);
		record(log, "pair_visual_hit", parent.name, "source_id", page.id, "covered_pixels", pixels);
		return pixels > 0 || draw.draw(gfx, page, target, readback, false) > 0;
	}
	if (page.parent)
		record(log, "pair_visual_retire", page.parent, "source_id", page.id, "reason", "different_query");
	page = {};
	for (const auto* match : matches)
	{
		std::string vertices, indices;
		rsg_geometry::StaticVisual visual{};
		if (!parent.source.read_visual(*match, parent.index.placement(), vertices, indices, visual))
			continue;
		bytes_read += vertices.size() + indices.size();
		PairVisualPage candidate;
		if (!candidate.upload(gfx, visual, *draw.vertex_code.Get()))
			continue;
		unsigned pixels = draw.draw(gfx, candidate, target, readback, true);
		if (!pixels)
			pixels = draw.draw(gfx, candidate, target, readback, false);
		if (!pixels)
			continue;
		candidate.parent = parent.name;
		page = std::move(candidate);
		record(log, "pair_indexed_draw", parent.name, "source_id", page.id, "indices", visual.index_count,
			"material_ref", visual.material, "placement_x", visual.placement[0], "placement_z", visual.placement[2],
			"source_window_bytes", vertices.size() + indices.size(), "covered_pixels", pixels, "base_vertex", 0, "base_index", 0);
		return true;
	}
	return false;
}

bool walk_pair_seam(Graphics& gfx, std::ofstream& log)
{
	FixtureMap map;
	if (!load_outlands_map(map, log, true))
		return false;
	StreamState stream({2.0, 12.0, 0.8});
	const auto& south = *map.regions[0];
	const auto& north = *map.regions[1];
	const float z_edge = float(south.spec.bounds.z.max);
	const float x = map.start_x;
	Fvector at{x, south.spec.probe.y, z_edge};
	unsigned frame = 0;
	if (!wait_outlands_residency(map, stream, gfx, log, at, south, &north, frame))
	{
		stream.shutdown(map, log, frame, at);
		return false;
	}
	CDB::COLLIDER collider;
	Camera camera(map);
	float y = 0;
	bool ready = ray_ground(collider, *south.collision, x, z_edge - 8.f, y, south.spec.probe.y + 2.f, 5.f);
	camera.position.set(x, y + eye_height, z_edge - 8.f);
	constexpr unsigned steps = 64;
	unsigned passed = 0, crossed = 0;
	double max_rise = 0;
	while (ready && passed < steps)
	{
		const Fvector before = camera.position;
		stream.update(map, gfx, log, ++frame, before, 0, 8.f);
		const auto step = evaluate_movement(map, camera, collider, 0, 8.f, 1.f / 32.f);
		if (!step.allowed)
		{
			record(log, "pair_walk_blocked", "step", passed + 1, "z", before.z,
				"reason", step.unready ? step.unready->spec.name.c_str() : "no_reachable_cdb_ground");
			break;
		}
		camera.position.set(step.x, step.ground + eye_height, step.z);
		max_rise = std::max(max_rise, std::abs(double(camera.position.y) - before.y));
		++passed;
		if (before.z <= z_edge && step.z > z_edge)
		{
			crossed += north.last_attach_frame < frame;
			record(log, "pair_walk_cross", "world_x", x, "world_z", step.z, "ground_y", step.ground,
				"north_attach_frame", north.last_attach_frame, "frame", frame);
		}
	}
	at = camera.position;
	at.z = z_edge + 64.f;
	for (unsigned clear = 0; clear < 2; ++clear)
		stream.update(map, gfx, log, ++frame, at, 0, 0);
	const auto released = inspect_slots(map, at, 0, 0);
	stream.shutdown(map, log, frame, at);
	const bool walk_ok = passed == steps && crossed == 1 && released.used == 0 && released.cdb_bytes == 0;
	record(log, "pair_walk_stop", "steps", passed, "expected", steps, "ready_seams", crossed,
		"max_step_m", max_rise, "final_z", camera.position.z, "after_clear_retirements", stream.clear_retirements,
		"retired_both", int(released.used == 0), "walk_verified", int(walk_ok));
	return walk_ok;
}

int run_pair_check(std::ofstream& log)
{
	record(log, "pair_check_start", "version", XRAY_MT_VERSION, "mode", "source_indexed_geometry_and_stitched_cdb");
	Graphics gfx;
	if (!create_check_device(gfx, log))
		return 2;
	ComPtr<ID3D11Texture2D> target, readback;
	PairDraw draw;
	if (!create_gpu_targets(gfx, target, readback, log) || !draw.create(*gfx.device.Get()))
		return 2;

	PairParent parents[]{{"wm03_airfield"}, {"wm05_river_valley"}};
	for (auto& parent : parents)
	{
		const std::string base = "OutlandsPair/";
		if (!parent.index.load(base + "index/" + parent.name + ".rsgidx") ||
			!parent.source.open(base + "levels/" + parent.name + "/level"))
		{
			record(log, "pair_check_failed", "open_original_index_or_level", parent.name);
			return 2;
		}
		record(log, "pair_index_open", parent.name, "original_static_records", parent.index.size(),
			"spatial_cells", parent.index.cell_count(), "spanning_records", parent.index.broad_count());
	}
	PairVisualPage page;
	size_t bytes_read = 0;
	constexpr Fvector query_positions[]{ {3261.f, 0, 2918.f}, {3261.f, 0, 2930.f} };
	const auto query = [&](unsigned parent)
	{
		return page_pair_visual(parents[parent], gfx, draw, *target.Get(), *readback.Get(), query_positions[parent], page,
			bytes_read, log);
	};
	bool visuals = query(0);
	const auto initial_bytes = bytes_read;
	visuals = visuals && query(0) && bytes_read == initial_bytes && query(1);
	const bool clear = parents[0].index.nearby(12000, 12000, 40, 16).empty() &&
		parents[1].index.nearby(12000, 12000, 40, 16).empty();
	if (page.parent)
		record(log, "pair_visual_retire", page.parent, "source_id", page.id, "reason", "clear_position");
	page = {};
	const auto before_revisit = bytes_read;
	visuals = visuals && clear && !page.geometry.vertices && query(0) && query(1) && bytes_read > before_revisit;
	page = {};
	const bool walked = walk_pair_seam(gfx, log);
	gfx.context->ClearState();
	record(log, "pair_check_stop", "indexed_draw_cache_verified", int(visuals), "source_window_bytes_read", bytes_read,
		"walking_route_verified", int(walked), "active_visual_pages", int(bool(page.geometry.vertices)));
	return visuals && walked ? 0 : 2;
}

int run_full_collision_check(std::ofstream& log)
{
	record(log, "full_collision_start", "version", XRAY_MT_VERSION, "bounds_m", 8,
		"maximum_candidate_faces", 65536, "mode", "indexed_original_cform");
	constexpr const char* names[]{"wm03_airfield", "wm05_river_valley"};
	rsg_cform_index::Index sources[std::size(names)];
	for (size_t i = 0; i < std::size(names); ++i)
	{
		const std::string parent = names[i];
		const auto status = sources[i].mount_spatial("OutlandsPair/spatial-collision/" + parent + ".rsgcis",
			"OutlandsPair/levels/" + parent + "/level.cform");
		if (status != rsg_cform_index::Status::ok)
		{
			record(log, "full_collision_failed", "open_source", parent, "status", int(status));
			return 2;
		}
	}

	Graphics gfx;
	if (!create_check_device(gfx, log))
		return 2;
	ComPtr<ID3D11Texture2D> target, readback;
	if (!create_gpu_targets(gfx, target, readback, log))
		return 2;

	struct Location { const char* name; unsigned parent; float x; float z; };
	constexpr Location locations[]{
		{"airfield_seam", 0, 3261.f, 2918.f}, {"river_valley_seam", 1, 3261.f, 2930.f},
		{"airfield_interior", 0, 4000.f, 424.f}, {"river_valley_interior", 1, 4335.f, 5424.f},
	};
	FixtureMap map;
	for (const auto& at : locations)
	{
		RegionSpec spec{};
		spec.name = at.name;
		spec.parent = names[at.parent];
		spec.filename = "indexed_original_cform";
		spec.bounds = {{at.x - 4.f, at.x + 4.f}, {at.z - 4.f, at.z + 4.f}};
		spec.color = at.parent ? Color{0.49f, 0.33f, 0.19f} : Color{0.19f, 0.40f, 0.37f};
		spec.source_geometry = true;
		spec.probe.set(at.x, 0, at.z);
		spec.indexed_collision = &sources[at.parent];
		map.regions.push_back(std::make_unique<Region>(std::move(spec)));
	}

	StreamState stream({1.0, 2.0, 0.25});
	CDB::COLLIDER collider;
	Fvector at{};
	const Region* previous = nullptr;
	unsigned frame = 0;
	unsigned passed = 0;
	constexpr unsigned route[]{0, 1, 2, 3, 0};
	for (const unsigned step : route)
	{
		const auto& chunk = *map.regions[step];
		at = chunk.spec.probe;
		const bool absent = chunk.state == Residency::absent;
		const bool loaded = wait_outlands_residency(map, stream, gfx, log, at, chunk, nullptr, frame);
		const bool retired = !previous || (previous->state == Residency::absent && !previous->vertices && !previous->collision);
		float ground = 0.f;
		const bool hit = loaded && ray_ground(collider, *chunk.collision, at.x, at.z, ground, 256.f, 512.f);
		const bool rendered = hit && check_offscreen_pixels(gfx, chunk, *target.Get(), *readback.Get(), log, nullptr, &ground);
		record(log, "full_collision_position", chunk.spec.name, "parent", chunk.spec.parent,
			"started_absent", int(absent), "prior_retired", int(retired), "ground_hit", int(hit),
			"ground_y", ground, "rendered", int(rendered));
		if (!absent || !retired || !rendered)
			break;
		previous = &chunk;
		++passed;
	}
	gfx.context->ClearState();
	stream.shutdown(map, log, frame, at);
	const auto released = inspect_slots(map, at, 0, 0);
	const bool verified = passed == std::size(route) && !released.used && !released.cdb_bytes && !released.vertex_bytes;
	record(log, "full_collision_stop", "positions_passed", passed, "expected", std::size(route),
		"peak_app_cdb_bytes", stream.peak_cdb_bytes, "peak_app_vertex_bytes", stream.peak_vertex_bytes,
		"final_cdb_bytes", released.cdb_bytes, "final_vertex_bytes", released.vertex_bytes, "verified", int(verified));
	return verified ? 0 : 2;
}

struct TimedPhase
{
	unsigned end_frame;
	bool flight;
	float vx, vz;
	Fvector look;
	const char* label;
	bool landing = false;
};

constexpr TimedPhase timed_phases[]{
	{126, false, walk_speed, 0, {1, 0, 0}, "walk_east"},
	{144, true, scalable_flight_speed, 0, {1, 0, 0}, "flight_east"},
	{171, true, -scalable_flight_speed, 0, {1, 0, 0}, "reverse_flight"},
	{181, true, 0, scalable_flight_speed, {0, 0, 1}, "turn_north"},
	{193, true, scalable_flight_speed, 0, {1, 0, 0}, "turn_east"},
	{205, true, 0, -scalable_flight_speed, {0, 0, -1}, "turn_south"},
	{217, true, scalable_flight_speed, 0, {1, 0, 0}, "turn_east_again"},
	{245, true, 0, 0, {-1, 0, 0}, "land", true},
	{330, false, -walk_speed, 0, {-1, 0, 0}, "walk_west"},
};
constexpr unsigned timed_frames = timed_phases[std::size(timed_phases) - 1].end_frame;
constexpr unsigned timed_expected_crosses = 12;

void draw_timed_scene(Graphics& gfx, const FixtureMap& map, const Camera& camera, Fvector look)
{
	const auto& at = camera.position;
	const auto view = XMMatrixLookToLH(XMVectorSet(at.x, at.y, at.z, 1),
		XMVectorSet(look.x, -0.22f, look.z, 0), XMVectorSet(0, 1, 0, 0));
	const auto projection = XMMatrixPerspectiveFovLH(XMConvertToRadians(65.f), 1.f, 0.1f, 96.f);
	XMFLOAT4X4 matrix;
	XMStoreFloat4x4(&matrix, XMMatrixMultiply(view, projection));
	gfx.context->UpdateSubresource(gfx.view_projection.Get(), 0, nullptr, &matrix, 0, 0);
	constexpr float sky[]{0.20f, 0.28f, 0.36f, 1.f};
	gfx.context->ClearRenderTargetView(gfx.target.Get(), sky);
	constexpr UINT stride = sizeof(Vertex), offset = 0;
	for (const auto& chunk : map.regions)
	{
		if (!chunk->vertices)
			continue;
		gfx.context->IASetVertexBuffers(0, 1, chunk->vertices.GetAddressOf(), &stride, &offset);
		gfx.context->Draw(chunk->vertex_count, 0);
	}
	ID3D11Buffer* unbound = nullptr;
	gfx.context->IASetVertexBuffers(0, 1, &unbound, &stride, &offset);
}

void report_interval_range(std::ofstream& log, const char* event, const char* label, double* samples, size_t used)
{
	if (!used)
		return;
	std::sort(samples, samples + used);
	const auto index = [used](size_t percent) { return (used * percent + 99) / 100 - 1; };
	record(log, event, label, "count", used, "p50_ms", samples[index(50)],
		"p95_ms", samples[index(95)], "p99_ms", samples[index(99)], "max_ms", samples[used - 1]);
}

template <size_t Count>
void report_intervals(std::ofstream& log, const char* label, std::array<double, Count> samples, size_t used)
{
	report_interval_range(log, "gpu_timed_intervals", label, samples.data(), used);
}

// Windows process-local, high-resolution timer on supported systems.
class FramePacer
{
	static HANDLE create_timer()
	{
		using CreateTimer = HANDLE(WINAPI*)(LPSECURITY_ATTRIBUTES, LPCWSTR, DWORD, DWORD);
		const auto create = reinterpret_cast<CreateTimer>(
			GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "CreateWaitableTimerExW"));
		constexpr DWORD high_resolution = 0x00000002;
		return create ? create(nullptr, nullptr, high_resolution, TIMER_MODIFY_STATE | SYNCHRONIZE) : nullptr;
	}
	HANDLE timer = create_timer();

public:
	~FramePacer() { if (timer) CloseHandle(timer); }
	bool high_resolution() const { return timer != nullptr; }
	void until(Clock::time_point deadline) const
	{
		const auto remaining = std::chrono::duration_cast<std::chrono::nanoseconds>(deadline - Clock::now()).count();
		if (remaining <= 0)
			return;
		LARGE_INTEGER due{};
		due.QuadPart = -(remaining + 99) / 100;
		if (!timer || !SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE) ||
			WaitForSingleObject(timer, 50) != WAIT_OBJECT_0)
			std::this_thread::sleep_until(deadline);
	}
};

int run_gpu_timed_check(std::ofstream& log)
{
	Graphics gfx;
	if (!create_check_device(gfx, log))
		return 2;
	FixtureMap map;
	if (!load_map(map, true, log, FixtureSize::timed))
		return 2;
	ComPtr<ID3D11Texture2D> target, readback;
	SampleTimer timer;
	if (!create_gpu_targets(gfx, target, readback, log) || !timer.create(*gfx.device.Get()))
	{
		record(log, "gpu_timed_failed", "targets_or_timestamp_queries");
		return 2;
	}

	StreamState stream({2.0, 5.0, 0.18});
	Camera camera(map);
	CDB::COLLIDER collider;
	const Region* current = region_at(map, camera.position.x, camera.position.z);
	unsigned warm_frames = 0;
	const auto warm_start = Clock::now();
	while (current && current->state != Residency::resident && current->state != Residency::failed &&
		elapsed_ms(warm_start) < 1000)
	{
		stream.update(map, gfx, log, ++warm_frames, camera.position, 0, 0, {0.4f, 0, 0});
		if (current->state != Residency::resident)
			Sleep(1);
	}
	record(log, "gpu_timed_warmup", "frames", warm_frames, "elapsed_ms", elapsed_ms(warm_start));
	if (!current || current->state != Residency::resident)
	{
		stream.shutdown(map, log, warm_frames, camera.position);
		return 2;
	}

	FramePacer pacer;
	constexpr auto period = std::chrono::nanoseconds(16666667);
	constexpr double slow_ms = 25.0;
	record(log, "gpu_timed_start", "version", XRAY_MT_VERSION, "frames", timed_frames, "nominal_hz", 60,
		"slow_threshold_ms", slow_ms, "clock", pacer.high_resolution() ? "waitable_timer" : "sleep_until",
		"target_extent", gpu_check_extent, "logical_bytes_per_texture", gpu_check_extent * gpu_check_extent * 4,
		"synthetic_fixed_steps", 1);
	const auto started = Clock::now();
	using QueryCycles = BOOL(WINAPI*)(HANDLE, PULONG64);
	const auto query_cycles = reinterpret_cast<QueryCycles>(
		GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "QueryThreadCycleTime"));
	ULONG64 total_thread_cycles = 0, max_thread_cycles = 0;
	unsigned thread_cycle_samples = 0;
	auto last_start = started;
	std::array<double, timed_frames> wall{}, work{}, work_without_sample{};
	unsigned phase_index = 0, completed = 0, crosses = 0, ready_earlier = 0, blocked = 0, misses = 0, slow = 0, samples = 0;
	unsigned walking_crosses = 0, flight_crosses = 0;
	const Region* launch_chunk = current;
	bool returned_after_reload = false;
	bool render_ok = true;
	for (unsigned i = 0; i < timed_frames && elapsed_ms(started) < 9000; ++i)
	{
		const auto scheduled = started + period * i;
		pacer.until(scheduled);
		const auto work_start = Clock::now();
		ULONG64 cycle_start = 0, cycle_end = 0;
		const bool measure_cycles = query_cycles && query_cycles(GetCurrentThread(), &cycle_start);
		if (i)
		{
			const double interval = std::chrono::duration<double, std::milli>(work_start - last_start).count();
			wall[i - 1] = interval;
			if (interval > slow_ms)
				++slow;
		}
		last_start = work_start;
		const bool phase_changed = i == 0 || i == timed_phases[phase_index].end_frame;
		if (i && phase_changed)
			++phase_index;
		const auto& phase = timed_phases[phase_index];
		const unsigned frame = warm_frames + i + 1;
		if (phase_changed)
		{
			camera.flying = phase.flight;
			record(log, "gpu_timed_phase", phase.label, "frame", frame, "x", camera.position.x, "z", camera.position.z,
				"mode", phase.flight ? "flight" : "walk", "vx", phase.vx, "vz", phase.vz,
				"look_x", phase.look.x, "look_z", phase.look.z);
		}
		stream.update(map, gfx, log, frame, camera.position, phase.vx, phase.vz,
			{phase.look.x * 0.4f, 0, phase.look.z * 0.4f});
		const auto step = evaluate_movement(map, camera, collider, phase.vx, phase.vz, 1.f / 60.f);
		if (phase.flight)
		{
			const float target_y = eye_height + (phase.landing ? 0.f : 10.f);
			constexpr float altitude_step = 22.f / 60.f;
			camera.position.y += std::clamp(target_y - camera.position.y, -altitude_step, altitude_step);
		}
		if (step.allowed)
		{
			camera.position.x = step.x;
			camera.position.z = step.z;
			if (!camera.flying)
				camera.position.y = step.ground + eye_height;
		}
		else
		{
			if (++blocked <= 16)
				record(log, "gpu_timed_blocked", "frame", frame, "phase", phase.label, "x", camera.position.x,
					"z", camera.position.z, "reason", step.unready ? step.unready->spec.name.c_str() : "no_ground");
		}

		const Region* arrived = region_at(map, camera.position.x, camera.position.z);
		const bool crossed = arrived && arrived != current;
		if (crossed)
		{
			current = arrived;
			const bool ready = arrived->last_attach_frame < frame;
			++crosses;
			ready_earlier += ready;
			walking_crosses += !camera.flying;
			flight_crosses += camera.flying;
			returned_after_reload |= arrived == launch_chunk && arrived->last_attach_frame > warm_frames;
			record(log, "gpu_timed_cross", arrived->spec.name, "frame", frame, "attach_frame",
				arrived->last_attach_frame, "ready_before", int(ready), "x", camera.position.x, "z", camera.position.z);
		}

		draw_timed_scene(gfx, map, camera, phase.look);
		double sample_ms = 0;
		if (current && current->vertices && (crossed || phase_changed || i + 1 == timed_frames))
		{
			const auto sample_start = Clock::now();
			render_ok = check_offscreen_pixels(gfx, *current, *target.Get(), *readback.Get(), log, &timer);
			sample_ms = elapsed_ms(sample_start);
			++samples;
		}
		const auto work_end = Clock::now();
		if (measure_cycles && query_cycles(GetCurrentThread(), &cycle_end) && cycle_end >= cycle_start)
		{
			const auto frame_cycles = cycle_end - cycle_start;
			total_thread_cycles += frame_cycles;
			max_thread_cycles = std::max(max_thread_cycles, frame_cycles);
			++thread_cycle_samples;
		}
		work[i] = std::chrono::duration<double, std::milli>(work_end - work_start).count();
		work_without_sample[i] = std::max(0.0, work[i] - sample_ms);
		misses += work_end > scheduled + period;
		++completed;
		if (!render_ok)
			break;
	}
	const double measured_elapsed_ms = elapsed_ms(started);
	report_intervals(log, "wall_between_frame_starts", wall, completed > 0 ? completed - 1 : 0);
	report_intervals(log, "cpu_stage_wall_with_samples", work, completed);
	report_intervals(log, "cpu_stage_wall_without_samples", work_without_sample, completed);
	record(log, "gpu_timed_main_thread_cycles", "frames", thread_cycle_samples, "total", total_thread_cycles,
		"max_per_frame", max_thread_cycles);
	gfx.context->ClearState();
	stream.shutdown(map, log, warm_frames + completed, camera.position);
	const bool route_verified = completed == timed_frames && render_ok && blocked == 0 &&
		crosses == timed_expected_crosses && crosses == ready_earlier &&
		walking_crosses > 0 && flight_crosses > 0 && stream.clear_retirements > 0 && returned_after_reload;
	record(log, "gpu_timed_stop", "frames", completed, "elapsed_ms", measured_elapsed_ms, "blocked_frames", blocked,
		"slow_intervals", slow, "deadline_misses", misses, "seams", crosses, "expected_seams", timed_expected_crosses,
		"ready_before_seams", ready_earlier,
		"walking_seams", walking_crosses, "flight_seams", flight_crosses, "after_clear_retirements", stream.clear_retirements,
		"returned_after_reload", int(returned_after_reload), "readback_samples", samples,
		"peak_resident", stream.peak_resident, "peak_app_vertex_bytes", stream.peak_vertex_bytes,
		"route_verified", int(route_verified));
	return route_verified ? 0 : 2;
}

struct WalkRoute
{
	const char* name;
	float x, z;
	bool east;
	bool stitched;
	unsigned parent;
};

constexpr const char* walk_parents[]{"wm03_airfield", "wm05_river_valley"};
constexpr WalkRoute matched_routes[]{
	{"airfield_interior", 4008, 400, false, false, 0},
	{"river_valley_interior", 4311, 5432, true, false, 1},
	{"x06_edge", 3261, 2900, false, true, 0},
};

FixtureMap make_walk_map(const WalkRoute& route, rsg_cform_index::Index (&sources)[2])
{
	FixtureMap map;
	map.start_x = route.x;
	map.start_z = route.z;
	for (unsigned i = 0; i < 4; ++i)
	{
		const float travel = 16.f * i;
		const float x = route.x + (route.east ? travel : 0);
		const float z = route.z + (route.east ? 0 : travel);
		const unsigned parent = route.stitched ? unsigned(i >= 2) : route.parent;
		RegionSpec spec{};
		spec.name = std::string(route.name) + "_tile_" + std::to_string(i);
		spec.parent = walk_parents[parent];
		spec.bounds = {{x - 8.f, x + 8.f}, {z - 8.f, z + 8.f}};
		spec.color = parent ? Color{0.49f, 0.33f, 0.19f} : Color{0.19f, 0.40f, 0.37f};
		spec.source_geometry = true;
		spec.probe.set(x, 0, z);
		if (route.stitched && (i == 1 || i == 2))
		{
			spec.filename = "regions/" + spec.parent + "_x06_stitched.cfrm";
			spec.probe.z = i == 1 ? 2918.f : 2930.f;
			spec.probe.y = i == 1 ? 15.9875f : 17.2625f;
		}
		else
		{
			spec.filename = "indexed_original_cform";
			spec.indexed_collision = &sources[parent];
		}
		if (i == 0)
			map.extent = spec.bounds;
		else
			expand_extent(map.extent, spec.bounds);
		map.regions.push_back(std::make_unique<Region>(std::move(spec)));
	}
	return map;
}

bool sample_walk_tile(Graphics& gfx, const Region& chunk, CDB::COLLIDER& collider,
	ID3D11Texture2D& target, ID3D11Texture2D& readback, std::ofstream& log)
{
	if (!chunk.collision || !chunk.vertices)
		return false;
	float y = 0;
	return ray_ground(collider, *chunk.collision, chunk.spec.probe.x, chunk.spec.probe.z, y, 256.f, 512.f) &&
		check_offscreen_pixels(gfx, chunk, target, readback, log, nullptr, &y);
}

struct PacedWalk
{
	const char* name;
	std::array<Fvector, 4> directions;
	unsigned legs;
	unsigned expected_crosses;
	unsigned expected_parent_crosses;
	bool sample_fixed_intervals;
	bool require_walking_retirement;
};

constexpr unsigned check_walk_hz = 32;
constexpr unsigned junction_bench_hz = 60;
constexpr unsigned junction_bench_repeats = 5;
constexpr unsigned walk_distance_m = 48;
constexpr unsigned walk_seconds = 6;
constexpr unsigned max_paced_walk_frames = walk_seconds * junction_bench_hz + 32;

struct ProcessResourceSamples
{
	IDXGIAdapter3& adapter;
	Clock::time_point next_sample{};
	unsigned samples = 0, memory_errors = 0, vram_errors = 0;
	SIZE_T working_set_start = 0, working_set_end = 0, working_set_peak = 0;
	SIZE_T private_start = 0, private_end = 0, private_sampled_peak = 0;
	UINT64 vram_start = 0, vram_end = 0, vram_sampled_peak = 0, vram_budget_min = 0, vram_budget_end = 0;

	void sample(bool force = false)
	{
		const auto now = Clock::now();
		if (!force && now < next_sample)
			return;
		next_sample = now + std::chrono::milliseconds(250);

		PROCESS_MEMORY_COUNTERS_EX memory{};
		memory.cb = sizeof(memory);
		if (K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), memory.cb))
		{
			if (!samples)
			{
				working_set_start = memory.WorkingSetSize;
				private_start = memory.PrivateUsage;
			}
			working_set_end = memory.WorkingSetSize;
			working_set_peak = memory.PeakWorkingSetSize;
			private_end = memory.PrivateUsage;
			private_sampled_peak = std::max(private_sampled_peak, private_end);
		}
		else
			++memory_errors;

		DXGI_QUERY_VIDEO_MEMORY_INFO local{};
		if (SUCCEEDED(adapter.QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &local)))
		{
			if (!samples)
			{
				vram_start = local.CurrentUsage;
				vram_budget_min = local.Budget;
			}
			vram_end = local.CurrentUsage;
			vram_sampled_peak = std::max(vram_sampled_peak, vram_end);
			vram_budget_min = std::min(vram_budget_min, local.Budget);
			vram_budget_end = local.Budget;
		}
		else
			++vram_errors;
		++samples;
	}
};

struct JunctionBenchmark : ProcessResourceSamples
{
	explicit JunctionBenchmark(IDXGIAdapter3& adapter) : ProcessResourceSamples{adapter} {}
	unsigned frames = 0, steps = 0, blocked = 0, slow = 0, misses = 0, crosses = 0, ready = 0, parent_crosses = 0;
	unsigned walking_retirements = 0, retirements = 0, readback_samples = 0;
	size_t vertex_bytes_peak = 0, cdb_bytes_peak = 0, residual_vertex_bytes_peak = 0, residual_cdb_bytes_peak = 0;
	std::vector<double> intervals, active, active_without_readback;
};

bool process_cpu_ticks(ULONGLONG& ticks)
{
	FILETIME created{}, exited{}, kernel{}, user{};
	if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user))
		return false;
	const auto as_ticks = [](const FILETIME& time)
	{
		return (ULONGLONG(time.dwHighDateTime) << 32) | time.dwLowDateTime;
	};
	ticks = as_ticks(kernel) + as_ticks(user);
	return true;
}

bool run_paced_walk(const PacedWalk& route, FixtureMap& map, Graphics& gfx, ID3D11Texture2D& target,
	ID3D11Texture2D& readback, std::ofstream& log, JunctionBenchmark* benchmark = nullptr)
{
	const unsigned hz = benchmark ? junction_bench_hz : check_walk_hz;
	const unsigned expected_steps = walk_seconds * hz;
	const unsigned sample_interval = expected_steps / 4;
	const unsigned max_frames = expected_steps + 32;
	const double slow_limit = 1500.0 / hz;
	const auto frame_offset = [hz](unsigned frame) { return std::chrono::nanoseconds(1'000'000'000LL * frame / hz); };
	Camera camera(map);
	CDB::COLLIDER collider;
	StreamState stream({2.f, 5.f, 0.75f});
	unsigned frame = 0;
	const auto warm_start = Clock::now();
	const auto* current = region_at(map, camera.position.x, camera.position.z);
	const bool loaded = current && wait_outlands_residency(map, stream, gfx, log, camera.position, *current, nullptr, frame);
	float y = 0;
	const bool grounded = loaded && ray_ground(collider, *current->collision, camera.position.x, camera.position.z, y, 256.f, 512.f);
	bool pixels = grounded && sample_walk_tile(gfx, *current, collider, target, readback, log);
	const auto indexed = static_cast<size_t>(std::count_if(map.regions.begin(), map.regions.end(), [](const auto& region)
	{
		return region->spec.indexed_collision != nullptr;
	}));
	record(log, "matched_walk_start", route.name, "x", map.start_x, "z", map.start_z, "heading", route.directions[0].x ? "east" : "north",
		"warmup_wall_ms", elapsed_ms(warm_start), "starting_tile_loaded", int(grounded), "warmup_pixels", int(pixels),
		"indexed_tiles", indexed, "stitched_tiles", map.regions.size() - indexed, "legs", route.legs);
	if (!grounded)
	{
		stream.shutdown(map, log, frame, camera.position);
		const auto slots = inspect_slots(map, camera.position, 0, 0);
		record(log, "matched_walk_stop", route.name, "stage", "warmup", "verified", 0,
			"final_cdb_bytes", slots.cdb_bytes, "final_vertex_bytes", slots.vertex_bytes);
		return false;
	}
	camera.position.y = y + eye_height;
	const unsigned steps_per_leg = expected_steps / route.legs;
	std::array<Fvector, 5> waypoints{};
	waypoints[0].set(map.start_x, 0, map.start_z);
	const float leg_distance = float(walk_distance_m) / route.legs;
	for (unsigned i = 0; i < route.legs; ++i)
	{
		waypoints[i + 1].set(waypoints[i].x + route.directions[i].x * leg_distance, 0,
			waypoints[i].z + route.directions[i].z * leg_distance);
	}
	FramePacer pacer;
	const auto started = Clock::now();
	auto previous_start = started;
	std::array<double, max_paced_walk_frames> wall{}, work{}, without_readback{};
	unsigned frames = 0, walked = 0, blocked = 0, slow = 0, misses = 0, crosses = 0, ready = 0, samples = 1;
	unsigned prior_leg = 0, parent_crosses = 0;
	double max_step = 0;
	while (frames < max_frames && walked < expected_steps && elapsed_ms(started) < 8500)
	{
		const auto due = started + frame_offset(frames);
		pacer.until(due);
		const auto begin = Clock::now();
		if (frames)
		{
			const auto interval = std::chrono::duration<double, std::milli>(begin - previous_start).count();
			wall[frames - 1] = interval;
			slow += interval > slow_limit;
		}
		previous_start = begin;
		const unsigned leg = walked / steps_per_leg;
		const auto direction = route.directions[leg];
		const float vx = direction.x * walk_speed, vz = direction.z * walk_speed;
		const Fvector forward{direction.x * 0.25f, 0.f, direction.z * 0.25f};
		camera.yaw = std::atan2(direction.x, direction.z);
		if (leg != prior_leg)
		{
			record(log, "matched_walk_turn", route.name, "frame", frame + 1, "x", camera.position.x, "z", camera.position.z,
				"yaw_rad", camera.yaw, "heading_x", direction.x, "heading_z", direction.z);
			prior_leg = leg;
		}
		stream.update(map, gfx, log, ++frame, camera.position, vx, vz, forward);
		MovementStep step;
		if (benchmark)
		{
			// Fixed leg origins avoid accumulating float error across seam endpoints at 60 Hz.
			const float travel = leg_distance * (float(walked % steps_per_leg + 1) / steps_per_leg);
			step = evaluate_movement_to(map, camera, collider, waypoints[leg].x + direction.x * travel,
				waypoints[leg].z + direction.z * travel);
		}
		else
			step = evaluate_movement(map, camera, collider, vx, vz, 1.f / check_walk_hz);
		const bool moved = step.allowed && (step.x != camera.position.x || step.z != camera.position.z);
		if (moved)
		{
			max_step = std::max(max_step, std::abs(double(step.ground + eye_height) - camera.position.y));
			camera.position.set(step.x, step.ground + eye_height, step.z);
			++walked;
		}
		else if (++blocked <= 8)
			record(log, "matched_walk_blocked", route.name, "frame", frame, "x", camera.position.x, "z", camera.position.z,
				"reason", step.unready ? step.unready->spec.name.c_str() : "no_reachable_cdb_ground");

		double sample_ms = 0;
		const auto* arrived = region_at(map, camera.position.x, camera.position.z);
		const bool crossed = arrived && arrived != current;
		if (crossed)
		{
			const bool parent_crossed = arrived->spec.parent != current->spec.parent;
			parent_crosses += parent_crossed;
			current = arrived;
			++crosses;
			const bool before = current->last_attach_frame < frame;
			ready += before;
			record(log, "matched_walk_cross", route.name, current->spec.name, "frame", frame, "attach_frame",
				current->last_attach_frame, "ready_before", int(before), "ready_wall_lead_ms", elapsed_ms(current->attached_at),
				"x", camera.position.x, "z", camera.position.z, "ground_y", step.ground,
				"parent", current->spec.parent, "parent_crossed", int(parent_crossed));
		}
		const bool sample = route.sample_fixed_intervals ? moved && walked % sample_interval == 0 : crossed || walked == expected_steps;
		if (sample)
		{
			const auto sample_start = Clock::now();
			pixels = sample_walk_tile(gfx, *current, collider, target, readback, log) && pixels;
			sample_ms = elapsed_ms(sample_start);
			++samples;
		}

		const auto end = Clock::now();
		work[frames] = std::chrono::duration<double, std::milli>(end - begin).count();
		without_readback[frames] = std::max(0.0, work[frames] - sample_ms);
		misses += end > started + frame_offset(frames + 1);
		++frames;
		if (benchmark)
			benchmark->sample();
	}
	const auto walk_ms = elapsed_ms(started);
	const auto walking_retirements = stream.clear_retirements;
	if (benchmark)
		benchmark->sample(true);
	record(log, "matched_walk_intervals", route.name, "slow_threshold_ms", slow_limit);
	report_intervals(log, "wall_between_frame_starts", wall, frames > 0 ? frames - 1 : 0);
	report_intervals(log, "active_work_with_readback", work, frames);
	report_intervals(log, "active_work_without_readback", without_readback, frames);

	const auto clear_start = Clock::now();
	Fvector outside = camera.position;
	outside.x += route.directions[0].x * 96.f;
	outside.z += route.directions[0].z * 96.f;
	for (unsigned i = 0; i < map.regions.size(); ++i)
		stream.update(map, gfx, log, ++frame, outside, 0, 0);
	stream.shutdown(map, log, frame, outside);
	const auto slots = inspect_slots(map, outside, 0, 0);
	const auto clear_elapsed = elapsed_ms(clear_start);
	const bool verified = walked == expected_steps && blocked == 0 && crosses == route.expected_crosses && ready == crosses &&
		parent_crosses == route.expected_parent_crosses && camera.position.x == waypoints[route.legs].x &&
		camera.position.z == waypoints[route.legs].z && pixels &&
		(!route.sample_fixed_intervals || samples == 5) &&
		slots.used == 0 && slots.cdb_bytes == 0 && slots.vertex_bytes == 0 &&
		(!route.require_walking_retirement || walking_retirements > 0);
	record(log, "matched_walk_stop", route.name, "frames", frames, "steps", walked, "expected", expected_steps,
		"wall_elapsed_ms", walk_ms, "blocked_frames", blocked, "slow_intervals", slow, "deadline_misses", misses,
		"crosses", crosses, "ready_before_crosses", ready, "max_step_m", max_step, "final_x", camera.position.x,
		"final_z", camera.position.z, "pixel_samples", samples, "pixel_samples_verified", int(pixels),
		"walking_retirements", walking_retirements, "out_of_range_retirements_total", stream.clear_retirements,
		"after_clear_wall_ms", clear_elapsed, "peak_resident", stream.peak_resident, "peak_app_cdb_bytes", stream.peak_cdb_bytes,
		"peak_app_vertex_bytes", stream.peak_vertex_bytes, "final_cdb_bytes", slots.cdb_bytes,
		"final_vertex_bytes", slots.vertex_bytes, "verified", int(verified), "parent_crosses", parent_crosses);
	if (benchmark)
	{
		benchmark->frames += frames;
		benchmark->steps += walked;
		benchmark->blocked += blocked;
		benchmark->slow += slow;
		benchmark->misses += misses;
		benchmark->crosses += crosses;
		benchmark->ready += ready;
		benchmark->parent_crosses += parent_crosses;
		benchmark->walking_retirements += walking_retirements;
		benchmark->retirements += stream.clear_retirements;
		benchmark->readback_samples += samples;
		benchmark->vertex_bytes_peak = std::max(benchmark->vertex_bytes_peak, stream.peak_vertex_bytes);
		benchmark->cdb_bytes_peak = std::max(benchmark->cdb_bytes_peak, stream.peak_cdb_bytes);
		benchmark->residual_vertex_bytes_peak = std::max(benchmark->residual_vertex_bytes_peak, slots.vertex_bytes);
		benchmark->residual_cdb_bytes_peak = std::max(benchmark->residual_cdb_bytes_peak, slots.cdb_bytes);
		benchmark->intervals.insert(benchmark->intervals.end(), wall.begin(), wall.begin() + (frames ? frames - 1 : 0));
		benchmark->active.insert(benchmark->active.end(), work.begin(), work.begin() + frames);
		benchmark->active_without_readback.insert(benchmark->active_without_readback.end(), without_readback.begin(),
			without_readback.begin() + frames);
		benchmark->sample(true);
	}
	return verified;
}

int run_matched_walk_check(std::ofstream& log)
{
	record(log, "matched_compare_start", "version", XRAY_MT_VERSION, "distance_m", 48, "speed_mps", walk_speed,
		"nominal_hz", 32, "step_m", 0.25, "readback_target_extent", gpu_check_extent);
	Graphics gfx;
	if (!create_check_device(gfx, log))
		return 2;
	ComPtr<ID3D11Texture2D> target, readback;
	if (!create_gpu_targets(gfx, target, readback, log))
		return 2;
	rsg_cform_index::Index sources[2];
	for (unsigned i = 0; i < std::size(sources); ++i)
	{
		const std::string parent = walk_parents[i];
		const auto status = sources[i].mount_spatial("OutlandsPair/spatial-collision/" + parent + ".rsgcis",
			"OutlandsPair/levels/" + parent + "/level.cform");
		if (status != rsg_cform_index::Status::ok)
		{
			record(log, "matched_compare_failed", "open_source", parent, "status", int(status));
			return 2;
		}
	}
	unsigned verified = 0;
	for (const auto& route : matched_routes)
	{
		auto map = make_walk_map(route, sources);
		const Fvector direction{route.east ? 1.f : 0.f, 0.f, route.east ? 0.f : 1.f};
		verified += run_paced_walk({route.name, {direction}, 1, 3, unsigned(route.stitched), false, true},
			map, gfx, *target.Get(), *readback.Get(), log);
	}
	gfx.context->ClearState();
	record(log, "matched_compare_stop", "scenes_passed", verified, "expected", std::size(matched_routes));
	return verified == std::size(matched_routes) ? 0 : 2;
}

constexpr float junction_tile_edge = 16.f;
constexpr char junction_manifest[] = "OutlandsJunction/world.txt";
constexpr struct JunctionParent
{
	const char* name;
	const char* directory;
	RegionRect bounds;
	Color color;
} junction_parents[] = {
	{"wm03_airfield", "OutlandsPair", {{-5000, 0}, {-5000, 0}}, {0.19f, 0.40f, 0.37f}},
	{"wm06_burnt_flats", "OutlandsJunction", {{0, 5000}, {-5000, 0}}, {0.49f, 0.33f, 0.19f}},
	{"wm05_river_valley", "OutlandsPair", {{-5000, 0}, {0, 5000}}, {0.25f, 0.52f, 0.23f}},
	{"wm08_great_lake", "OutlandsJunction", {{0, 5000}, {0, 5000}}, {0.21f, 0.31f, 0.56f}},
};

struct JunctionTile
{
	int x, z;

	RegionRect bounds() const
	{
		return {{x * junction_tile_edge, (x + 1) * junction_tile_edge},
			{z * junction_tile_edge, (z + 1) * junction_tile_edge}};
	}
};

constexpr JunctionTile junction_connectors[]{{-2, -1}, {-1, -1}, {0, -1}, {1, -1}, {-1, 0}, {0, 0}};

class JunctionWorld
{
	std::array<rsg_cform_index::Index, std::size(junction_parents)> sources;
	std::array<float, std::size(junction_connectors)> connector_heights{};

public:
	bool mount(std::ofstream& log)
	{
		std::string text;
		if (!read_bounded_text(junction_manifest, 4096, text))
		{
			record(log, "junction_manifest_failed", junction_manifest, "missing_or_invalid_file");
			return false;
		}
		std::istringstream input(text);
		std::string id;
		if (!(input >> id) || id != "RSG_OUTLANDS_JUNCTION_V1")
		{
			record(log, "junction_manifest_failed", junction_manifest, "invalid_header");
			return false;
		}
		std::array<rsg_cform_index::Point, std::size(junction_parents)> translations{};
		for (size_t i = 0; i < translations.size(); ++i)
		{
			auto& tr = translations[i];
			if (!(input >> id >> tr.x >> tr.y >> tr.z) || id != junction_parents[i].name ||
				!has_coordinate(tr.x) || !has_coordinate(tr.y) || !has_coordinate(tr.z))
			{
				record(log, "junction_manifest_failed", junction_manifest, "invalid_parent", junction_parents[i].name);
				return false;
			}
		}
		for (size_t i = 0; i < connector_heights.size(); ++i)
		{
			int x, z;
			const auto tile = junction_connectors[i];
			if (!(input >> x >> z >> connector_heights[i]) || x != tile.x || z != tile.z || !has_coordinate(connector_heights[i]))
			{
				record(log, "junction_manifest_failed", junction_manifest, "invalid_connector", tile.x, tile.z);
				return false;
			}
		}
		input >> std::ws;
		if (!input.eof())
		{
			record(log, "junction_manifest_failed", junction_manifest, "trailing_data");
			return false;
		}

		for (size_t i = 0; i < sources.size(); ++i)
		{
			const auto& parent = junction_parents[i];
			const std::string directory = parent.directory;
			const auto status = sources[i].mount_spatial(directory + "/spatial-collision/" + parent.name + ".rsgcis",
				directory + "/levels/" + parent.name + "/level.cform");
			const auto& tr = translations[i];
			if (status != rsg_cform_index::Status::ok || !sources[i].set_world_translation(tr))
			{
				record(log, "junction_parent_failed", parent.name, "index_status", int(status));
				return false;
			}
			const auto bounds = parent.bounds;
			record(log, "junction_parent_mounted", parent.name, "min_x", bounds.x.min, "max_x", bounds.x.max,
				"min_z", bounds.z.min, "max_z", bounds.z.max, "translation_x", tr.x, "translation_y", tr.y,
				"translation_z", tr.z, "source_faces", sources[i].face_count(), "source_vertices", sources[i].vertex_count());
		}
		return true;
	}

	bool add_tile(FixtureMap& map, const std::string& name, float x, float z)
	{
		constexpr float half = junction_tile_edge / 2;
		RegionSpec spec{};
		spec.name = name;
		spec.bounds = {{x - half, x + half}, {z - half, z + half}};
		spec.probe.set(x, 0, z);
		spec.source_geometry = true;
		for (size_t i = 0; i < sources.size(); ++i)
		{
			const auto& parent = junction_parents[i];
			const auto bounds = parent.bounds;
			if (spec.bounds.x.min < bounds.x.min || spec.bounds.x.max > bounds.x.max ||
				spec.bounds.z.min < bounds.z.min || spec.bounds.z.max > bounds.z.max)
				continue;
			spec.parent = parent.name;
			spec.color = parent.color;
			spec.indexed_collision = &sources[i];
			spec.filename = "indexed_original_cform";
			break;
		}
		if (!spec.indexed_collision)
			return false;
		for (size_t i = 0; i < std::size(junction_connectors); ++i)
		{
			const auto tile = junction_connectors[i];
			const auto bounds = tile.bounds();
			if (bounds.x.min != spec.bounds.x.min || bounds.z.min != spec.bounds.z.min)
				continue;
			spec.filename = "OutlandsJunction/regions/junction_" + std::to_string(tile.x) + "_" + std::to_string(tile.z) + ".cfrm";
			spec.probe.y = connector_heights[i];
			spec.indexed_collision = nullptr;
			break;
		}
		map.regions.push_back(std::make_unique<Region>(std::move(spec)));
		return true;
	}
};

FixtureMap junction_map(float x, float z)
{
	FixtureMap map;
	map.extent = {{-5000, 5000}, {-5000, 5000}};
	map.parent_count = std::size(junction_parents);
	map.start_x = x;
	map.start_z = z;
	return map;
}

bool add_junction_loop(JunctionWorld& world, FixtureMap& map)
{
	return world.add_tile(map, "junction_sw", -8, -8) && world.add_tile(map, "junction_se", 8, -8) &&
		world.add_tile(map, "junction_nw", -8, 8) && world.add_tile(map, "junction_ne", 8, 8);
}

bool run_junction_center_check(JunctionWorld& world, Graphics& gfx, ID3D11Texture2D& target,
	ID3D11Texture2D& readback, std::ofstream& log)
{
	auto map = junction_map(-0.5f, -0.5f);
	if (!add_junction_loop(world, map))
		return false;
	StreamState stream({2.f, 5.f, 0.75f});
	CDB::COLLIDER collider;
	unsigned frame = 0, resident = 0, hits = 0, verified_pixels = 0, steps = 0;
	Fvector center{0, 0, 0};
	const auto deadline = Clock::now() + std::chrono::seconds(1);
	do
	{
		stream.update(map, gfx, log, ++frame, center, 0, 0);
		resident = static_cast<unsigned>(std::count_if(map.regions.begin(), map.regions.end(), [](const auto& chunk)
		{
			return chunk->state == Residency::resident && chunk->collision && chunk->vertices;
		}));
		if (resident == map.regions.size())
			break;
		Sleep(1);
	} while (Clock::now() < deadline);

	bool reached_center = false;
	float lowest = std::numeric_limits<float>::max(), highest = std::numeric_limits<float>::lowest();
	if (resident == map.regions.size())
	{
		for (const auto& chunk : map.regions)
		{
			float y = 0;
			const bool hit = ray_ground(collider, *chunk->collision, 0, 0, y, chunk->spec.probe.y + 0.25f, 0.5f);
			if (hit)
			{
				lowest = std::min(lowest, y);
				highest = std::max(highest, y);
				++hits;
			}
			record(log, "junction_center_ray", chunk->spec.parent, "hit", int(hit), "ground_y", y,
				"attach_frame", chunk->last_attach_frame);
		}
	}
	const bool lined_up = hits == map.regions.size() && highest - lowest <= 0.04f;
	if (lined_up)
	{
		center.y = highest + eye_height;
		begin_offscreen_sample(gfx, 0, highest + 5.f, 0);
		clear_offscreen_sample(gfx);
		for (const auto& chunk : map.regions)
			draw_offscreen_chunk(gfx, *chunk);
		constexpr UINT low = gpu_check_extent / 2 - 4, high = gpu_check_extent / 2 + 4;
		OffscreenPixel pixels[]{{low, high}, {high, high}, {low, low}, {high, low}};
		UINT row_pitch = 0;
		if (read_offscreen_sample(gfx, target, readback, log, pixels, std::size(pixels),
			Clock::now() + std::chrono::seconds(1), row_pitch))
		{
			for (size_t i = 0; i < std::size(pixels); ++i)
			{
				const auto& pixel = pixels[i];
				const auto& chunk = *map.regions[i];
				const bool verified = pixel.matches(chunk.spec.color);
				verified_pixels += verified;
				record(log, "junction_center_pixel", chunk.spec.parent, "pixel_x", pixel.x, "pixel_y", pixel.y,
					"rgba", +pixel.rgba[0], +pixel.rgba[1], +pixel.rgba[2], +pixel.rgba[3], "verified", int(verified));
			}
		}
		Camera camera(map);
		float ground = 0;
		if (ray_ground(collider, *map.regions.front()->collision, camera.position.x, camera.position.z, ground, highest + 0.25f, 0.5f))
		{
			camera.position.y = ground + eye_height;
			for (; steps < 4; ++steps)
			{
				stream.update(map, gfx, log, ++frame, camera.position, walk_speed, walk_speed);
				const auto step = evaluate_movement(map, camera, collider, walk_speed, walk_speed, 1.f / 32.f);
				if (!step.allowed)
					break;
				camera.position.set(step.x, step.ground + eye_height, step.z);
				reached_center |= step.x == 0.f && step.z == 0.f;
				record(log, "junction_center_step", "frame", frame, "x", step.x, "z", step.z, "ground_y", step.ground);
			}
		}
	}
	stream.shutdown(map, log, frame, center);
	const auto slots = inspect_slots(map, center, 0, 0);
	const bool verified = lined_up && verified_pixels == std::size(junction_parents) && reached_center && steps == 4 &&
		slots.used == 0 && slots.cdb_bytes == 0 && slots.vertex_bytes == 0;
	record(log, "junction_center_stop", "attached_at_center", resident, "corner_ground_hits", hits,
		"corner_height_spread_m", lined_up ? highest - lowest : -1.f, "quadrant_pixels_verified", verified_pixels,
		"center_reached", int(reached_center), "diagonal_steps", steps, "final_slots", slots.used, "verified", int(verified));
	return verified;
}

bool run_junction_source_probe(JunctionWorld& world, float x, float z, const char* label, Graphics& gfx,
	ID3D11Texture2D& target, ID3D11Texture2D& readback, std::ofstream& log)
{
	auto map = junction_map(x, z);
	if (!world.add_tile(map, label, x, z))
		return false;
	const auto& chunk = *map.regions.front();
	StreamState stream({2.f, 5.f, 0.75f});
	CDB::COLLIDER collider;
	const Fvector at{x, 0, z};
	unsigned frame = 0;
	const bool pixels = chunk.spec.indexed_collision && wait_outlands_residency(map, stream, gfx, log, at, chunk, nullptr, frame) &&
		sample_walk_tile(gfx, chunk, collider, target, readback, log);
	stream.shutdown(map, log, frame, at);
	const auto slots = inspect_slots(map, at, 0, 0);
	const bool verified = pixels && slots.used == 0 && slots.cdb_bytes == 0 && slots.vertex_bytes == 0;
	record(log, "junction_source_probe", label, chunk.spec.parent, "x", x, "z", z, "final_slots", slots.used, "verified", int(verified));
	return verified;
}

constexpr struct JunctionControl
{
	const char* name;
	float x, z;
	bool east;
	unsigned parent_crosses;
} junction_controls[]{
	{"junction_airfield_interior", -2492, -2524, false, 0},
	{"junction_river_interior", -2524, 2508, true, 0},
	{"junction_south_edge", -24, -8, true, 1},
};
constexpr unsigned junction_scene_count = std::size(junction_controls) + 1;

bool run_junction_walks(JunctionWorld& world, Graphics& gfx, ID3D11Texture2D& target, ID3D11Texture2D& readback,
	std::ofstream& log, unsigned& scenes, JunctionBenchmark* benchmark = nullptr)
{
	for (const auto& route : junction_controls)
	{
		auto map = junction_map(route.x, route.z);
		const Fvector direction{route.east ? 1.f : 0.f, 0.f, route.east ? 0.f : 1.f};
		for (unsigned i = 0; i < 4; ++i)
		{
			const float travel = junction_tile_edge * i;
			if (!world.add_tile(map, std::string(route.name) + "_tile_" + std::to_string(i),
				route.x + travel * direction.x, route.z + travel * direction.z))
			{
				record(log, "junction_route_failed", route.name, "construct_tile", i);
				return false;
			}
		}
		scenes += run_paced_walk({route.name, {direction}, 1, 3, route.parent_crosses, true, true},
			map, gfx, target, readback, log, benchmark);
	}
	auto loop = junction_map(-6, -6);
	if (!add_junction_loop(world, loop))
	{
		record(log, "junction_route_failed", "junction_loop", "construct_tile");
		return false;
	}
	const PacedWalk junction_walk{"junction_loop", {Fvector{1, 0, 0}, Fvector{0, 0, 1}, Fvector{-1, 0, 0}, Fvector{0, 0, -1}},
		4, 4, 4, true, false};
	scenes += run_paced_walk(junction_walk, loop, gfx, target, readback, log, benchmark);
	return true;
}

int run_junction_benchmark(JunctionWorld& world, Graphics& gfx, ID3D11Texture2D& target, ID3D11Texture2D& readback,
	IDXGIAdapter3& adapter, std::ofstream& log)
{
	JunctionBenchmark bench{adapter};
	constexpr unsigned expected_scenes = junction_bench_repeats * junction_scene_count;
	constexpr unsigned expected_steps = expected_scenes * walk_seconds * junction_bench_hz;
	bench.intervals.reserve(expected_steps);
	bench.active.reserve(expected_steps);
	bench.active_without_readback.reserve(expected_steps);
	const DWORD logical_cpus = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
	ULONGLONG cpu_start = 0, cpu_end = 0;
	if (!logical_cpus || !process_cpu_ticks(cpu_start))
	{
		record(log, "junction_bench_failed", "process_cpu_start");
		return 2;
	}
	const auto started = Clock::now();
	bench.sample(true);
	if (bench.memory_errors || bench.vram_errors)
	{
		record(log, "junction_bench_failed", "resource_baseline", "memory_errors", bench.memory_errors, "vram_errors", bench.vram_errors);
		return 2;
	}

	unsigned scenes = 0;
	for (unsigned repeat = 1; repeat <= junction_bench_repeats; ++repeat)
	{
		record(log, "junction_bench_repeat", "index", repeat, "count", junction_bench_repeats);
		if (!run_junction_walks(world, gfx, target, readback, log, scenes, &bench))
			break;
	}
	gfx.context->ClearState();
	bench.sample(true);
	const bool cpu_ok = process_cpu_ticks(cpu_end) && cpu_end >= cpu_start;
	const double suite_ms = elapsed_ms(started);
	const double cpu_ms = cpu_ok ? (cpu_end - cpu_start) / 10000.0 : 0.0;
	const double equivalent_core_pct = cpu_ms * 100.0 / suite_ms;
	const double interval_ms = std::accumulate(bench.intervals.begin(), bench.intervals.end(), 0.);
	const double paced_fps = interval_ms > 0 ? 1000.0 * bench.intervals.size() / interval_ms : 0.;
	const bool resources_ok = cpu_ok && !bench.memory_errors && !bench.vram_errors;
	const bool verified = scenes == expected_scenes && bench.steps == expected_steps && resources_ok;
	record(log, "junction_bench_summary", "scenes_passed", scenes, "expected_scenes", expected_scenes,
		"frames", bench.frames, "steps", bench.steps, "expected_steps", expected_steps, "suite_wall_ms", suite_ms,
		"frame_start_span_ms", interval_ms, "paced_fps", paced_fps, "blocked_frames", bench.blocked,
		"slow_intervals", bench.slow, "deadline_misses", bench.misses, "crosses", bench.crosses, "ready_before_crosses", bench.ready,
		"parent_crosses", bench.parent_crosses, "walking_retirements", bench.walking_retirements,
		"out_of_range_retirements_total", bench.retirements, "readback_samples", bench.readback_samples,
		"peak_app_vertex_bytes", bench.vertex_bytes_peak, "peak_app_cdb_bytes", bench.cdb_bytes_peak,
		"max_post_route_app_vertex_bytes", bench.residual_vertex_bytes_peak, "max_post_route_app_cdb_bytes",
		bench.residual_cdb_bytes_peak, "verified", int(verified));
	record(log, "junction_bench_resources", "process_cpu_valid", int(cpu_ok), "process_cpu_total_ms", cpu_ms,
		"process_cpu_avg_pct_all_logical", equivalent_core_pct / logical_cpus, "process_cpu_avg_pct_one_logical", equivalent_core_pct,
		"logical_cpus", logical_cpus, "sample_count", bench.samples, "working_set_start_bytes", bench.working_set_start,
		"working_set_end_bytes", bench.working_set_end, "process_lifetime_peak_working_set_bytes", bench.working_set_peak,
		"private_commit_start_bytes", bench.private_start, "private_commit_end_bytes", bench.private_end,
		"sampled_peak_private_commit_bytes", bench.private_sampled_peak, "dxgi_node", 0,
		"dxgi_process_local_start_bytes", bench.vram_start, "dxgi_process_local_end_bytes", bench.vram_end,
		"dxgi_process_local_sampled_peak_bytes", bench.vram_sampled_peak, "dxgi_process_local_min_budget_bytes", bench.vram_budget_min,
		"dxgi_process_local_end_budget_bytes", bench.vram_budget_end, "memory_errors", bench.memory_errors, "vram_errors", bench.vram_errors);
	report_interval_range(log, "junction_bench_intervals", "wall_between_frame_starts", bench.intervals.data(), bench.intervals.size());
	report_interval_range(log, "junction_bench_intervals", "active_work_with_readback", bench.active.data(), bench.active.size());
	report_interval_range(log, "junction_bench_intervals", "active_work_without_readback",
		bench.active_without_readback.data(), bench.active_without_readback.size());
	return verified ? 0 : 2;
}

int run_junction_check(std::ofstream& log, bool benchmark)
{
	const unsigned hz = benchmark ? junction_bench_hz : check_walk_hz;
	if (benchmark)
		log << std::setprecision(9);
	record(log, benchmark ? "junction_bench_start" : "junction_check_start", "version", XRAY_MT_VERSION,
		"world_width_m", 10000, "world_depth_m", 10000, "logical_area_km2", 100, "distance_m", walk_distance_m,
		"speed_mps", walk_speed, "nominal_hz", hz, "step_m", double(walk_speed) / hz,
		"readback_target_extent", gpu_check_extent, "interactive", 0);
	if (benchmark)
		record(log, "junction_bench_scope", "paced_collision_streaming_with_sampled_offscreen_readbacks",
			"repeats", junction_bench_repeats, "routes_per_repeat", junction_scene_count, "resource_sample_period_ms", 250,
			"resource_window", "route_suite_including_warmup_and_teardown", "interval_window", "within_routes");
	JunctionWorld world;
	if (!world.mount(log))
		return 2;
	Graphics gfx;
	ComPtr<IDXGIAdapter3> adapter;
	if (!create_check_device(gfx, log, benchmark ? &adapter : nullptr))
		return 2;
	ComPtr<ID3D11Texture2D> target, readback;
	if (!create_gpu_targets(gfx, target, readback, log))
		return 2;
	if (benchmark)
		return run_junction_benchmark(world, gfx, *target.Get(), *readback.Get(), *adapter.Get(), log);

	unsigned scenes = 0;
	if (!run_junction_walks(world, gfx, *target.Get(), *readback.Get(), log, scenes))
		return 2;
	const bool center = run_junction_center_check(world, gfx, *target.Get(), *readback.Get(), log);
	const bool burnt = run_junction_source_probe(world, 2500, -2500, "burnt_flats_original", gfx, *target.Get(), *readback.Get(), log);
	const bool lake = run_junction_source_probe(world, 2500, 2500, "great_lake_original", gfx, *target.Get(), *readback.Get(), log);
	gfx.context->ClearState();
	const bool verified = scenes == junction_scene_count && center && burnt && lake;
	record(log, "junction_check_stop", "scenes_passed", scenes, "expected", junction_scene_count,
		"center_verified", int(center), "additional_original_probes", int(burnt) + int(lake), "verified", int(verified));
	return verified ? 0 : 2;
}

bool check_movement_gate(std::ofstream& log)
{
	FixtureMap map;
	map.regions.push_back(std::make_unique<Region>(RegionSpec{"left", "", {{-10, 0}, {0, 10}}, {}}));
	map.regions.push_back(std::make_unique<Region>(RegionSpec{"right", "", {{0, 10}, {0, 10}}, {}}));
	auto& left = *map.regions[0];
	auto& right = *map.regions[1];
	bool passed = true;
	const auto check = [&log, &passed](const char* name, bool result)
	{
		record(log, "check_movement", name, result ? "pass" : "fail");
		passed &= result;
	};
	check("unready_seam", unready_on_path(map, {0, 12, 2}, 0, 8) != nullptr);
	left.state = Residency::resident;
	check("one_unready_seam", unready_on_path(map, {0, 12, 2}, 0, 8) == &right);
	check("retreat_from_seam", unready_on_path(map, {0, 12, 5}, -2, 5) == nullptr);
	check("corner_contact", unready_on_path(map, {-1, 12, 1}, 1, -1) == nullptr);
	check("fast_cross", unready_on_path(map, {-8, 12, 5}, 8, 5) == &right);
	right.state = Residency::resident;
	check("ready_cross", unready_on_path(map, {-8, 12, 5}, 8, 5) == nullptr);
	return passed;
}

bool check_chunk_budget(const FixtureMap& map, std::ofstream& log)
{
	FixtureMap pressure;
	const Fvector camera{0, 12, 0};
	const Rank incoming = request_rank({{24, 88}, {-32, 32}}, camera, 100.f, 0.f);
	for (unsigned i = 0; i < resident_slots; ++i)
	{
		// Exercise saturation with synthetic residency metadata. No fixture
		// or GPU state is needed to exercise the actual admission rule.
		pressure.regions.push_back(std::make_unique<Region>(RegionSpec{"protected", "", {{-32, 32}, {-32, 32}}, {}}));
		pressure.regions.back()->state = Residency::resident;
	}
	const auto pinned = inspect_slots(pressure, camera, 100.f, 0.f);
	const bool rejects_protected = pinned.used == resident_slots && !pinned.admits(incoming);
	record(log, "check_budget", "all_residents_protected", rejects_protected ? "pass" : "fail");

	pressure.regions.pop_back();
	constexpr RegionRect off_path{{-16, 48}, {32, 96}};
	pressure.regions.push_back(std::make_unique<Region>(RegionSpec{"off_path", "", off_path, {}}));
	pressure.regions.back()->state = Residency::resident;
	const auto reclaimable = inspect_slots(pressure, camera, 100.f, 0.f);
	const bool admits_after_eviction = reclaimable.used == resident_slots && reclaimable.admits(incoming) &&
		reclaimable.victim == pressure.regions.back().get() &&
		approach_region(off_path, camera.x, camera.z, 100.f, 0.f, true, distances).wanted;
	record(log, "check_budget", "displace_off_path_retained", admits_after_eviction ? "pass" : "fail");

	const Fvector seam{-0.5f, 12.f, -32.f};
	const auto* left = region_at(map, seam.x, seam.z);
	const auto* right = region_at(map, 0.5f, seam.z);
	unsigned left_wanted = 0;
	unsigned right_wanted = 0;
	for (const auto& chunk : map.regions)
	{
		const Rank rank = request_rank(chunk->spec.bounds, seam, 100.f, 0.f);
		if (!rank.wanted)
			continue;
		if (left && chunk->spec.parent == left->spec.parent)
			++left_wanted;
		if (right && chunk->spec.parent == right->spec.parent)
			++right_wanted;
	}
	const bool partial_parents = left && right && left->spec.parent != right->spec.parent &&
		left_wanted > 0 && left_wanted < chunks_per_parent && right_wanted > 0 && right_wanted < chunks_per_parent;
	record(log, "check_budget", "partial_parents_at_seam", partial_parents ? "pass" : "fail",
		"left_chunks_wanted", left_wanted, "right_chunks_wanted", right_wanted);
	return rejects_protected && admits_after_eviction && partial_parents;
}

bool check_camera_prefetch(std::ofstream& log)
{
	const Fvector at{0, 12, 0}, east{1, 0, 0}, west{-1, 0, 0};
	constexpr RegionRect front{{48, 64}, {-8, 8}}, rear{{-64, -48}, {-8, 8}},
		near_rear{{-20, -4}, {-8, 8}}, side{{-8, 8}, {48, 64}}, release_only{{94, 110}, {-8, 8}};
	const Rank stationary_front = request_rank(front, at, 0, 0, distances, east);
	const Rank stationary_rear = request_rank(rear, at, 0, 0, distances, east);
	const Rank reverse_rear = request_rank(rear, at, -100, 0, distances, east);
	const Rank strafe = request_rank(side, at, 0, 100, distances, east);
	bool passed = true;
	const auto check = [&log, &passed](const char* name, bool result)
	{
		record(log, "check_camera_prefetch", name, result ? "pass" : "fail");
		passed &= result;
	};
	check("stationary_front_over_far_rear", stationary_front.wanted && stationary_front.view_only && !stationary_rear.wanted);
	check("turn_retargets", request_rank(rear, at, 0, 0, distances, west).wanted &&
		!request_rank(front, at, 0, 0, distances, west).wanted);
	check("near_rear_retained", request_rank(near_rear, at, 0, 0, distances, east, true).wanted);
	check("reverse_path_over_camera", reverse_rear.direct && higher_priority(reverse_rear, stationary_front));
	check("strafe_path_over_camera", strafe.direct && higher_priority(strafe, stationary_front));
	check("camera_release_hysteresis", !request_rank(release_only, at, 0, 0, distances, east).wanted &&
		request_rank(release_only, at, 0, 0, distances, east, true).wanted);
	return passed;
}

int check_map(std::ofstream& log)
{
	FixtureMap map;
	if (!load_map(map, true, log))
		return 2;
	record(log, "check_start", "version", XRAY_MT_VERSION, "parents", map.parent_count, "chunks", map.regions.size(),
		"resident_slot_limit", resident_slots);
	unsigned passed = 0;
	for (const auto& region : map.regions)
	{
		const auto start = Clock::now();
		const char* failure = nullptr;
		const auto payload = prepare_region(region->spec, failure);
		if (!payload)
		{
			record(log, "check_failed", region->spec.name, failure);
			continue;
		}
		++passed;
		record(log, "check_region", region->spec.name, "parent", region->spec.parent, "prepare_ms", elapsed_ms(start),
			"render_vertices", payload->mesh.size(), "collision_triangles", payload->collision->get_tris_count(),
			"collision_center_hit", 1);
	}
	const bool movement_passed = check_movement_gate(log);
	const bool budget_passed = check_chunk_budget(map, log);
	const bool camera_passed = check_camera_prefetch(log);
	record(log, "check_stop", "passed", passed, "expected", map.regions.size(), "movement_passed", int(movement_passed),
		"budget_passed", int(budget_passed), "camera_prefetch_passed", int(camera_passed));
	return passed == map.regions.size() && movement_passed && budget_passed && camera_passed ? 0 : 2;
}

constexpr char terrain_height_path[] = "OutlandsJunction/terrain-lod/height.rsglod";
constexpr char terrain_atlas_path[] = "OutlandsJunction/terrain-lod/atlas.rsgtex";
constexpr float terrain_sky[]{0.61f, 0.72f, 0.75f, 1.f};

const char* chunk_distance_name(terrain_lod::ChunkDistance distance)
{
	using terrain_lod::ChunkDistance;
	switch (distance)
	{
	case ChunkDistance::low: return "Low";
	case ChunkDistance::high: return "High";
	default: return "Default";
	}
}

terrain_lod::ChunkDistance startup_chunk_distance(std::ofstream& log, terrain_lod::ChunkDistance fallback)
{
	using terrain_lod::ChunkDistance;
	int count = 0;
	const auto arguments = CommandLineToArgvW(GetCommandLineW(), &count);
	if (!arguments)
		return fallback;
	ChunkDistance distance = fallback;
	for (int i = 1; i < count; ++i)
	{
		if (wcscmp(arguments[i], L"-rsg_streaming_terrain_chunk_distance") != 0)
			continue;
		const auto value = i + 1 < count ? arguments[i + 1] : L"";
		if (_wcsicmp(value, L"low") == 0)
			distance = ChunkDistance::low;
		else if (_wcsicmp(value, L"high") == 0)
			distance = ChunkDistance::high;
		else
		{
			if (_wcsicmp(value, L"default") == 0)
				distance = ChunkDistance::normal;
			else
			{
				distance = fallback;
				record(log, "terrain_lod_chunk_distance_invalid", "using", chunk_distance_name(distance));
			}
		}
	}
	LocalFree(arguments);
	return distance;
}

struct TerrainCamera
{
	float x = -1800.f, z = 350.f;
	float yaw = 0.39f, pitch = -0.085f;
	float clearance = 5.f;
};

constexpr TerrainCamera outlands_overview{0.f, 0.f, XM_PIDIV2, -1.555f, 9400.f};
constexpr TerrainCamera outlands_junction{0.f, -460.f, XM_PIDIV2, -0.75f, 440.f};
constexpr wchar_t outlands_title[] = L"Outlands Connected | Airfield / Burnt Flats / River Valley / Great Lake";

void log_outlands_camera(std::ofstream& log, const char* preset, const char* input, const TerrainCamera& camera)
{
	record(log, "outlands_connected_camera", "preset", preset, "input", input, "x", camera.x, "z", camera.z,
		"clearance_m", camera.clearance, "yaw_rad", camera.yaw, "pitch_rad", camera.pitch);
}

bool warm_terrain(terrain_lod::Terrain& terrain, Graphics& gfx, const TerrainCamera& camera, std::ofstream& log)
{
	for (unsigned i = 0; i != terrain_lod::patch_count; ++i)
	{
		if (!terrain.update(*gfx.device.Get(), camera.x, camera.z, log))
			return false;
		if (!terrain.activity().pending)
			return terrain.tier_at(camera.x, camera.z) == terrain_lod::near_tier;
	}
	record(log, "terrain_lod_failed", "warmup_incomplete");
	return false;
}

terrain_lod::FrameDraw draw_terrain(const terrain_lod::Terrain& terrain, Graphics& gfx, const TerrainCamera& camera)
{
	const auto eye = XMVectorSet(camera.x, terrain.ground(camera.x, camera.z) + camera.clearance, camera.z, 1.f);
	const float cp = std::cos(camera.pitch);
	const auto heading = XMVectorSet(std::cos(camera.yaw) * cp, std::sin(camera.pitch), std::sin(camera.yaw) * cp, 0.f);
	const auto view = XMMatrixLookToLH(eye, heading, XMVectorSet(0, 1, 0, 0));
	const auto projection = XMMatrixPerspectiveFovLH(XMConvertToRadians(65.f),
		float(terrain_lod::width) / terrain_lod::height, 0.5f, terrain_lod::far_clip);
	BoundingFrustum camera_frustum, world_frustum;
	BoundingFrustum::CreateFromMatrix(camera_frustum, projection);
	camera_frustum.Transform(world_frustum, XMMatrixInverse(nullptr, view));
	XMFLOAT4X4 view_projection;
	XMStoreFloat4x4(&view_projection, XMMatrixMultiply(view, projection));
	gfx.context->UpdateSubresource(gfx.view_projection.Get(), 0, nullptr, &view_projection, 0, 0);
	gfx.context->ClearRenderTargetView(gfx.target.Get(), terrain_sky);
	gfx.context->ClearDepthStencilView(gfx.depth.Get(), D3D11_CLEAR_DEPTH, 1.f, 0);
	return terrain.draw(*gfx.context.Get(), world_frustum);
}

bool create_terrain_targets(Graphics& gfx, ComPtr<ID3D11Texture2D>& color, ComPtr<ID3D11Texture2D>& readback,
	std::ofstream& log)
{
	D3D11_TEXTURE2D_DESC desc{};
	desc.Width = terrain_lod::width;
	desc.Height = terrain_lod::height;
	desc.MipLevels = 1;
	desc.ArraySize = 1;
	desc.SampleDesc.Count = 1;
	desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	desc.BindFlags = D3D11_BIND_RENDER_TARGET;
	const auto check = [&log](HRESULT status, const char* name)
	{
		if (FAILED(status))
			record(log, "terrain_lod_failed", name, status);
		return SUCCEEDED(status);
	};
	if (!check(gfx.device->CreateTexture2D(&desc, nullptr, color.GetAddressOf()), "color_texture") ||
		!check(gfx.device->CreateRenderTargetView(color.Get(), nullptr, gfx.target.GetAddressOf()), "color_view"))
		return false;
	desc.Usage = D3D11_USAGE_STAGING;
	desc.BindFlags = 0;
	desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	if (!check(gfx.device->CreateTexture2D(&desc, nullptr, readback.GetAddressOf()), "readback_texture"))
		return false;
	desc.Usage = D3D11_USAGE_DEFAULT;
	desc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
	desc.CPUAccessFlags = 0;
	desc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
	ComPtr<ID3D11Texture2D> depth;
	return check(gfx.device->CreateTexture2D(&desc, nullptr, depth.GetAddressOf()), "depth_texture") &&
		check(gfx.device->CreateDepthStencilView(depth.Get(), nullptr, gfx.depth.GetAddressOf()), "depth_view") &&
		configure_pipeline(gfx, log, terrain_lod::width, terrain_lod::height, true);
}

struct TerrainPixels
{
	std::array<unsigned, terrain_lod::tier_count> tier{};
	unsigned sky = 0, far_horizon = 0, changed_rgb = 0, unexpected_alpha = 0;
};

bool inspect_terrain_pixels(Graphics& gfx, ID3D11Texture2D& color, ID3D11Texture2D& readback,
	TerrainPixels& pixels, std::ofstream& log)
{
	gfx.context->OMSetRenderTargets(0, nullptr, nullptr);
	gfx.context->CopyResource(&readback, &color);
	gfx.context->Flush();
	const auto deadline = Clock::now() + std::chrono::milliseconds(250);
	D3D11_MAPPED_SUBRESOURCE image{};
	HRESULT status;
	do
	{
		status = gfx.context->Map(&readback, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &image);
		if (status != DXGI_ERROR_WAS_STILL_DRAWING)
			break;
		Sleep(1);
	} while (Clock::now() < deadline);

	if (SUCCEEDED(status))
	{
		for (UINT z = 0; z != terrain_lod::height; ++z)
		{
			const auto* row = static_cast<const unsigned char*>(image.pData) + size_t(z) * image.RowPitch;
			for (UINT x = 0; x != terrain_lod::width; ++x)
			{
				const auto* pixel = row + 4 * x;
				if (pixel[3] == 255)
				{
					++pixels.sky;
					continue;
				}
				const unsigned tier = (pixel[3] + 32) / 64;
				if (!tier || tier > terrain_lod::tier_count || std::abs(int(pixel[3]) - 64 * int(tier)) > 1)
				{
					++pixels.unexpected_alpha;
					continue;
				}
				++pixels.tier[tier - 1];
				if (z && tier - 1 == terrain_lod::far_tier && (pixel - image.RowPitch)[3] == 255)
					++pixels.far_horizon;
				if (std::abs(int(pixel[0]) - 156) > 2 || std::abs(int(pixel[1]) - 184) > 2 ||
					std::abs(int(pixel[2]) - 191) > 2)
					++pixels.changed_rgb;
			}
		}
		gfx.context->Unmap(&readback, 0);
	}
	gfx.context->OMSetRenderTargets(1, gfx.target.GetAddressOf(), gfx.depth.Get());
	if (FAILED(status))
		record(log, "terrain_lod_failed", "readback_map", status);
	return SUCCEEDED(status);
}

bool wait_terrain_frame(ID3D11DeviceContext& context, ID3D11Query& query, std::ofstream& log)
{
	const auto deadline = Clock::now() + std::chrono::milliseconds(250);
	HRESULT status;
	do
	{
		status = context.GetData(&query, nullptr, 0, D3D11_ASYNC_GETDATA_DONOTFLUSH);
		if (status == S_OK)
			return true;
		if (FAILED(status))
			break;
		Sleep(1);
	} while (Clock::now() < deadline);
	record(log, "terrain_lod_failed", "gpu_completion", status);
	return false;
}

TerrainCamera terrain_benchmark_camera(float progress)
{
	constexpr std::array<XMFLOAT2, 5> route{{{-1800.f, 350.f}, {300.f, -1800.f}, {2360.f, 100.f},
		{240.f, 2150.f}, {-1800.f, 350.f}}};
	const float phase = progress * (route.size() - 1);
	const auto leg = std::min(static_cast<unsigned>(phase), static_cast<unsigned>(route.size() - 2));
	const float step = phase - leg;
	const auto& a = route[leg];
	const auto& b = route[leg + 1];
	const float dx = b.x - a.x, dz = b.y - a.y;
	// Keep a shallow look toward the distant skyline. The changing clearance also
	// samples a ground-near view and broad upper slopes along the same route.
	return {a.x + step * dx, a.y + step * dz, std::atan2(dz, dx), -0.07f,
		75.f + 39.f * std::sin(phase * XM_2PI)};
}

int run_terrain_distance_check(std::ofstream& log)
{
	using namespace terrain_lod;
	const auto camera = terrain_benchmark_camera(0.f);
	record(log, "terrain_lod_distance_start", "version", XRAY_MT_VERSION, "interactive", 0, "present", 0,
		"camera_x", camera.x, "camera_z", camera.z, "clearance_m", camera.clearance, "far_clip_m", far_clip);
	Graphics gfx;
	ComPtr<ID3D11Texture2D> color, readback;
	if (!create_check_device(gfx, log) || !create_terrain_targets(gfx, color, readback, log))
		return 2;
	Terrain terrain;
	if (!terrain.initialize(*gfx.device.Get(), terrain_height_path, log))
		return 2;

	struct Phase
	{
		ChunkDistance distance;
		unsigned near_patches, mid_patches;
	};
	// Expected counts are for the 400 m patch grid at this fixed camera position.
	constexpr std::array<Phase, 5> phases{{{ChunkDistance::low, 2, 18}, {ChunkDistance::normal, 6, 38},
		{ChunkDistance::high, 18, 96}, {ChunkDistance::low, 2, 18}, {ChunkDistance::high, 18, 96}}};
	std::array<size_t, phases.size()> bytes{};
	unsigned visible_patches = 0;
	bool verified = true;
	for (unsigned i = 0; i != phases.size(); ++i)
	{
		const auto phase = phases[i];
		const auto before = terrain.activity();
		terrain.set_chunk_distance(phase.distance);
		unsigned updates = 0;
		do
		{
			const auto previous = terrain.activity();
			if (!terrain.update(*gfx.device.Get(), camera.x, camera.z, log))
			{
				verified = false;
				break;
			}
			++updates;
			const auto& current = terrain.activity();
			const unsigned uploads = current.uploaded[near_tier] - previous.uploaded[near_tier] +
				current.uploaded[mid_tier] - previous.uploaded[mid_tier];
			verified &= uploads <= upload_limit && current.geometry_bytes <= terrain.geometry_byte_cap() &&
				current.resident[far_tier] == patch_count;
		} while (terrain.activity().pending && updates < patch_count);
		if (!verified)
			break;

		const auto& stats = terrain.activity();
		bytes[i] = stats.geometry_bytes;
		const auto draw = draw_terrain(terrain, gfx, camera);
		const unsigned total_drawn = draw.patches[far_tier] + draw.patches[mid_tier] + draw.patches[near_tier];
		if (!i)
			visible_patches = total_drawn;
		TerrainPixels pixels;
		const bool readback_ok = inspect_terrain_pixels(gfx, *color.Get(), *readback.Get(), pixels, log);
		const unsigned near_released = stats.retired[near_tier] - before.retired[near_tier];
		const unsigned mid_released = stats.retired[mid_tier] - before.retired[mid_tier];
		const size_t released_bytes = before.geometry_bytes > stats.geometry_bytes ? before.geometry_bytes - stats.geometry_bytes : 0;
		const bool phase_ok = readback_ok && !pixels.unexpected_alpha && pixels.sky && pixels.far_horizon && pixels.changed_rgb &&
			pixels.tier[near_tier] && pixels.tier[mid_tier] && pixels.tier[far_tier] && visible_patches == total_drawn &&
			stats.resident[near_tier] == phase.near_patches && stats.resident[mid_tier] == phase.mid_patches && !stats.pending &&
			terrain.tier_at(camera.x, camera.z) == near_tier;
		verified &= phase_ok;
		if (i == 3)
			verified &= updates == 1 && released_bytes && near_released == phases[2].near_patches - phases[3].near_patches &&
				mid_released == phases[2].mid_patches - phases[3].mid_patches && stats.uploaded == before.uploaded;
		record(log, "terrain_lod_distance_phase", "phase", i + 1, "setting", chunk_distance_name(phase.distance),
			"updates", updates, "pending", stats.pending, "near_resident", stats.resident[near_tier],
			"mid_resident", stats.resident[mid_tier], "far_resident", stats.resident[far_tier],
			"near_released", near_released, "mid_released", mid_released, "released_app_geometry_bytes", released_bytes,
			"app_geometry_bytes", stats.geometry_bytes, "drawn_patches", total_drawn, "near_pixels", pixels.tier[near_tier],
			"mid_pixels", pixels.tier[mid_tier], "far_pixels", pixels.tier[far_tier], "sky_pixels", pixels.sky,
			"far_skyline_transitions", pixels.far_horizon, "unexpected_alpha", pixels.unexpected_alpha, "verified", int(verified));
		if (!verified)
			break;
	}
	verified &= bytes[0] < bytes[1] && bytes[1] < bytes[2] && bytes[3] == bytes[0] && bytes[4] == bytes[2];
	const auto stats = terrain.activity();
	gfx.context->ClearState();
	terrain.release();
	const auto& released = terrain.activity();
	verified &= !released.geometry_bytes && released.resident == std::array<unsigned, tier_count>{};
	record(log, "terrain_lod_distance_summary", "max_uploads_per_update", stats.max_uploads_in_frame,
		"peak_app_geometry_bytes", stats.peak_geometry_bytes, "app_geometry_cap_bytes", terrain.geometry_byte_cap(),
		"post_release_app_geometry_bytes", released.geometry_bytes, "verified", int(verified));
	return verified ? 0 : 2;
}

int run_terrain_benchmark(std::ofstream& log)
{
	using namespace terrain_lod;
	constexpr unsigned hz = 60, seconds = 60, frames = hz * seconds, queue_depth = 4, proof_stride = 375;
	log << std::setprecision(9);
	record(log, "terrain_lod_bench_start", "version", XRAY_MT_VERSION, "width", width, "height", height,
		"perspective_fov_y_degrees", 65, "far_clip_m", far_clip, "target_hz", hz, "target_seconds", seconds,
		"interactive", 0, "present", 0, "gpu_queue_cap_frames", queue_depth, "scope", "derived_heightfield_preview");
	Graphics gfx;
	ComPtr<IDXGIAdapter3> adapter;
	ComPtr<ID3D11Texture2D> color, readback;
	if (!create_check_device(gfx, log, &adapter) || !create_terrain_targets(gfx, color, readback, log))
		return 2;
	Terrain terrain;
	if (!terrain.initialize(*gfx.device.Get(), terrain_height_path, log) ||
		!warm_terrain(terrain, gfx, terrain_benchmark_camera(0.f), log))
		return 2;

	std::array<ComPtr<ID3D11Query>, queue_depth> fence;
	const D3D11_QUERY_DESC event{D3D11_QUERY_EVENT, 0};
	for (auto& item : fence)
		if (FAILED(gfx.device->CreateQuery(&event, item.GetAddressOf())))
		{
			record(log, "terrain_lod_failed", "create_gpu_completion_query");
			return 2;
		}
	const FramePacer pacer;
	ProcessResourceSamples resources{*adapter.Get()};
	const DWORD logical_cpus = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
	ULONGLONG cpu_start = 0, cpu_end = 0;
	if (!logical_cpus || !process_cpu_ticks(cpu_start))
	{
		record(log, "terrain_lod_failed", "process_cpu_start");
		return 2;
	}
	const auto before = terrain.activity();
	std::array<unsigned, tier_count> minimum_draw{};
	minimum_draw.fill(UINT_MAX);
	std::array<unsigned, tier_count> maximum_draw{}, max_triangles{};
	std::array<uint64_t, tier_count> pixel_sum{};
	uint64_t sky_pixels = 0, far_horizon_pixels = 0, non_sky_rgb_pixels = 0;
	unsigned completed = 0, misses = 0, max_calls = 0, proof_frames = 0, camera_near_frames = 0;
	bool ok = true;
	std::vector<double> interval_ms, active_ms;
	interval_ms.reserve(frames - 1);
	active_ms.reserve(frames);
	resources.sample(true);
	if (resources.memory_errors || resources.vram_errors)
	{
		record(log, "terrain_lod_failed", "resource_baseline", "memory_errors", resources.memory_errors,
			"vram_errors", resources.vram_errors);
		return 2;
	}
	const auto started = Clock::now();
	auto last = started;
	for (unsigned frame = 0; frame != frames; ++frame)
	{
		const auto deadline = started + std::chrono::nanoseconds(1000000000LL * frame / hz);
		pacer.until(deadline);
		const auto begin = Clock::now();
		if (begin - started > std::chrono::seconds(80))
		{
			record(log, "terrain_lod_failed", "benchmark_wall_limit");
			ok = false;
			break;
		}
		if (frame)
			interval_ms.push_back(std::chrono::duration<double, std::milli>(begin - last).count());
		last = begin;
		misses += begin > deadline + std::chrono::nanoseconds(1000000000LL / hz);
		auto& query = fence[frame % queue_depth];
		if (frame >= queue_depth && !wait_terrain_frame(*gfx.context.Get(), *query.Get(), log))
		{
			ok = false;
			break;
		}
		const auto camera = terrain_benchmark_camera(float(frame) / (frames - 1));
		if (!terrain.update(*gfx.device.Get(), camera.x, camera.z, log))
		{
			ok = false;
			break;
		}
		camera_near_frames += terrain.tier_at(camera.x, camera.z) == near_tier;
		const auto draw = draw_terrain(terrain, gfx, camera);
		max_calls = std::max(max_calls, draw.calls);
		for (unsigned tier = 0; tier != tier_count; ++tier)
		{
			minimum_draw[tier] = std::min(minimum_draw[tier], draw.patches[tier]);
			maximum_draw[tier] = std::max(maximum_draw[tier], draw.patches[tier]);
			max_triangles[tier] = std::max(max_triangles[tier], draw.triangles[tier]);
		}
		gfx.context->End(query.Get());
		gfx.context->Flush();
		++completed;
		if (frame % proof_stride == 0 || frame + 1 == frames)
		{
			TerrainPixels pixels;
			if (!inspect_terrain_pixels(gfx, *color.Get(), *readback.Get(), pixels, log) || pixels.unexpected_alpha)
			{
				record(log, "terrain_lod_failed", "terrain_pixel_validation", "frame", frame,
					"unexpected_alpha", pixels.unexpected_alpha);
				ok = false;
				break;
			}
			++proof_frames;
			for (unsigned tier = 0; tier != tier_count; ++tier)
				pixel_sum[tier] += pixels.tier[tier];
			sky_pixels += pixels.sky;
			far_horizon_pixels += pixels.far_horizon;
			non_sky_rgb_pixels += pixels.changed_rgb;
			record(log, "terrain_lod_pixels", "frame", frame, "x", camera.x, "z", camera.z,
				"ground_y", terrain.ground(camera.x, camera.z), "camera_clearance_m", camera.clearance,
				"sky", pixels.sky, "far", pixels.tier[far_tier], "mid", pixels.tier[mid_tier], "near", pixels.tier[near_tier],
				"far_skyline_transitions", pixels.far_horizon, "terrain_rgb_distinct_from_sky", pixels.changed_rgb);
		}
		resources.sample();
		active_ms.push_back(elapsed_ms(begin));
	}

	for (unsigned i = completed > queue_depth ? completed - queue_depth : 0; i != completed; ++i)
		ok &= wait_terrain_frame(*gfx.context.Get(), *fence[i % queue_depth].Get(), log);
	const double wall_ms = elapsed_ms(started);
	const bool cpu_ok = process_cpu_ticks(cpu_end) && cpu_end >= cpu_start;
	resources.sample(true);
	const auto stats = terrain.activity();
	gfx.context->ClearState();
	terrain.release();
	const double elapsed_frames = std::accumulate(interval_ms.begin(), interval_ms.end(), 0.);
	const double paced_fps = elapsed_frames > 0. ? 1000. * interval_ms.size() / elapsed_frames : 0.;
	const double cpu_ms = cpu_ok ? (cpu_end - cpu_start) / 10000. : 0.;
	const double cpu_pct = cpu_ms * 100. / wall_ms;
	const bool tiers_visible = sky_pixels && pixel_sum[far_tier] && pixel_sum[mid_tier] && pixel_sum[near_tier] &&
		far_horizon_pixels && non_sky_rgb_pixels;
	const bool streaming = stats.promotions > before.promotions && stats.demotions > before.demotions &&
		stats.retired[near_tier] > before.retired[near_tier] && stats.retired[mid_tier] > before.retired[mid_tier] &&
		stats.uploaded[near_tier] > before.uploaded[near_tier] && stats.uploaded[mid_tier] > before.uploaded[mid_tier];
	const bool verified = ok && cpu_ok && !resources.memory_errors && !resources.vram_errors &&
		completed == frames && camera_near_frames == frames && tiers_visible && streaming &&
		!terrain.activity().geometry_bytes;
	record(log, "terrain_lod_bench_summary", "frames_completed", completed, "expected_frames", frames, "wall_ms", wall_ms,
		"paced_fps", paced_fps, "deadline_misses_1_period", misses, "precise_timer", int(pacer.high_resolution()),
		"proof_frames", proof_frames, "camera_near_frames", camera_near_frames, "max_draw_calls", max_calls,
		"far_skyline_transitions", far_horizon_pixels, "sky_pixels", sky_pixels, "terrain_rgb_distinct_from_sky", non_sky_rgb_pixels,
		"verified", int(verified));
	for (Tier tier : {far_tier, mid_tier, near_tier})
	{
		const char* name = tier == far_tier ? "far" : tier == mid_tier ? "mid" : "near";
		record(log, "terrain_lod_tier", name, "min_drawn_patches", completed ? minimum_draw[tier] : 0,
			"max_drawn_patches", maximum_draw[tier], "max_drawn_triangles", max_triangles[tier],
			"peak_resident_patches", stats.peak_resident[tier], "sampled_pixels", pixel_sum[tier],
			"route_uploads", stats.uploaded[tier] - before.uploaded[tier], "route_retirements", stats.retired[tier] - before.retired[tier]);
	}
	record(log, "terrain_lod_stream", "route_promotions", stats.promotions - before.promotions,
		"route_demotions", stats.demotions - before.demotions, "max_uploads_per_update", stats.max_uploads_in_frame,
		"peak_app_geometry_bytes", stats.peak_geometry_bytes, "post_release_app_geometry_bytes", terrain.activity().geometry_bytes);
	record(log, "terrain_lod_bench_resources", "process_cpu_valid", int(cpu_ok), "process_cpu_total_ms", cpu_ms,
		"process_cpu_avg_pct_all_logical", cpu_pct / logical_cpus, "process_cpu_avg_pct_one_logical", cpu_pct,
		"logical_cpus", logical_cpus, "sample_count", resources.samples, "working_set_start_bytes", resources.working_set_start,
		"working_set_end_bytes", resources.working_set_end, "process_lifetime_peak_working_set_bytes", resources.working_set_peak,
		"private_commit_start_bytes", resources.private_start, "private_commit_end_bytes", resources.private_end,
		"sampled_peak_private_commit_bytes", resources.private_sampled_peak, "dxgi_node", 0,
		"dxgi_process_local_start_bytes", resources.vram_start, "dxgi_process_local_end_bytes", resources.vram_end,
		"dxgi_process_local_sampled_peak_bytes", resources.vram_sampled_peak, "dxgi_process_local_min_budget_bytes", resources.vram_budget_min,
		"memory_errors", resources.memory_errors, "vram_errors", resources.vram_errors);
	if (!interval_ms.empty())
		report_interval_range(log, "terrain_lod_bench_intervals", "wall_between_frame_starts", interval_ms.data(), interval_ms.size());
	if (!active_ms.empty())
		report_interval_range(log, "terrain_lod_bench_intervals", "active_work_with_occasional_readback", active_ms.data(), active_ms.size());
	return verified ? 0 : 2;
}

int run_terrain_window(HINSTANCE instance, int show, std::ofstream& log, const GpuCheckAdapter& target, bool connected)
{
	using namespace terrain_lod;
	WNDCLASSW wc{};
	wc.lpfnWndProc = window_proc;
	wc.hInstance = instance;
	wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
	wc.lpszClassName = window_class;
	if (!RegisterClassW(&wc))
	{
		record(log, "terrain_lod_failed", "register_preview_window", GetLastError());
		return 2;
	}
	const DWORD style = WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
	RECT area{0, 0, width, height};
	AdjustWindowRect(&area, style, FALSE);
	HWND window = CreateWindowExW(0, window_class, connected ? outlands_title : window_title, style, CW_USEDEFAULT, CW_USEDEFAULT,
		area.right - area.left, area.bottom - area.top, nullptr, nullptr, instance, nullptr);
	if (!window)
	{
		record(log, "terrain_lod_failed", "create_preview_window", GetLastError());
		UnregisterClassW(window_class, instance);
		return 2;
	}

	Graphics gfx;
	Terrain terrain;
	TerrainCamera camera = connected ? outlands_overview : TerrainCamera{};
	terrain.set_chunk_distance(startup_chunk_distance(log, connected ? ChunkDistance::high : ChunkDistance::normal));
	int result = 2;
	if (create_check_device(gfx, log, nullptr, target) && create_graphics(window, gfx, log, true, connected) &&
		terrain.initialize(*gfx.device.Get(), terrain_height_path, log) &&
		(!connected || terrain.load_atlas(*gfx.device.Get(), *gfx.context.Get(), terrain_atlas_path, log)) &&
		warm_terrain(terrain, gfx, camera, log))
	{
		record(log, "terrain_lod_preview_start", "version", XRAY_MT_VERSION, "x", camera.x, "z", camera.z,
			"ground_y", terrain.ground(camera.x, camera.z), "camera_clearance_m", camera.clearance,
			"far_clip_m", far_clip, "chunk_distance", chunk_distance_name(terrain.chunk_distance()),
			"scope", connected ? "authored_overview_atlas_on_derived_heightfield" : "derived_heightfield_preview");
		const char* pending_preset_frame = connected ? "overview" : nullptr;
		if (connected)
			log_outlands_camera(log, "overview", "startup", camera);
		result = 0;
		ShowWindow(window, show);
		auto last = Clock::now();
		unsigned frame = 0;
		bool running = true;
		while (running)
		{
			const auto previous_distance = terrain.chunk_distance();
			MSG message{};
			while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
			{
				if (message.message == WM_QUIT)
				{
					running = false;
					break;
				}
				if (message.hwnd == window && message.message == WM_KEYDOWN && !(message.lParam & (1L << 30)) &&
					GetForegroundWindow() == window)
				{
					if (message.wParam == VK_F5 || message.wParam == VK_F6)
					{
						const int offset = message.wParam == VK_F5 ? -1 : 1;
						const int next = std::clamp(static_cast<int>(terrain.chunk_distance()) + offset,
							static_cast<int>(ChunkDistance::low), static_cast<int>(ChunkDistance::high));
						terrain.set_chunk_distance(static_cast<ChunkDistance>(next));
						continue;
					}
					if (connected && (message.wParam == VK_F7 || message.wParam == VK_F8))
					{
						const bool overview = message.wParam == VK_F7;
						camera = overview ? outlands_overview : outlands_junction;
						pending_preset_frame = overview ? "overview" : "junction";
						log_outlands_camera(log, pending_preset_frame, overview ? "F7" : "F8", camera);
						continue;
					}
				}
				TranslateMessage(&message);
				DispatchMessageW(&message);
			}
			if (!running)
				break;
			const auto now = Clock::now();
			const float dt = std::min(std::chrono::duration<float>(now - last).count(), 0.05f);
			last = now;
			if (GetForegroundWindow() == window)
			{
				if (down(VK_ESCAPE))
					break;
				camera.yaw = std::remainder(camera.yaw + float(int(down(VK_LEFT)) - int(down(VK_RIGHT))) * 1.6f * dt, XM_2PI);
				const float min_pitch = connected ? outlands_overview.pitch : -1.2f;
				camera.pitch = std::clamp(camera.pitch + float(int(down(VK_UP)) - int(down(VK_DOWN))) * dt, min_pitch, 1.2f);
				const float altitude_speed = connected ? camera.clearance * 0.35f : 0.f;
				const float max_clearance = connected ? outlands_overview.clearance : 260.f;
				camera.clearance = std::clamp(camera.clearance +
					float(int(down(VK_PRIOR)) - int(down(VK_NEXT))) * (45.f + altitude_speed) * dt, 2.4f, max_clearance);
				const float forward = float(int(down('W')) - int(down('S')));
				const float right = float(int(down('D')) - int(down('A')));
				const float scale = ((down(VK_SHIFT) ? 155.f + altitude_speed : 18.f + altitude_speed * 0.25f) * dt) /
					std::max(1.f, std::hypot(forward, right));
				const float cosine = std::cos(camera.yaw), sine = std::sin(camera.yaw);
				camera.x = std::clamp(camera.x + (forward * cosine + right * sine) * scale, world_min + 1.f, world_max - 1.f);
				camera.z = std::clamp(camera.z + (forward * sine - right * cosine) * scale, world_min + 1.f, world_max - 1.f);
			}
			if (IsIconic(window))
			{
				Sleep(50);
				continue;
			}
			if (!terrain.update(*gfx.device.Get(), camera.x, camera.z, log))
			{
				result = 2;
				break;
			}
			const auto drawn = draw_terrain(terrain, gfx, camera);
			const HRESULT presented = gfx.swap_chain->Present(1, 0);
			if (FAILED(presented))
			{
				record(log, "terrain_lod_failed", "preview_present", presented);
				result = 2;
				break;
			}
			if (presented == DXGI_STATUS_OCCLUDED)
				Sleep(35);
			if (pending_preset_frame && presented == S_OK)
			{
				record(log, "outlands_connected_present", "preset", pending_preset_frame, "frame", frame,
					"far_patches", drawn.patches[far_tier], "mid_patches", drawn.patches[mid_tier], "near_patches", drawn.patches[near_tier]);
				pending_preset_frame = nullptr;
			}
			const bool distance_changed = previous_distance != terrain.chunk_distance();
			const auto& activity = terrain.activity();
			if (distance_changed)
				record(log, "terrain_lod_chunk_distance", "setting", chunk_distance_name(terrain.chunk_distance()),
					"near_resident", activity.resident[near_tier], "mid_resident", activity.resident[mid_tier],
					"pending", activity.pending, "app_geometry_bytes", activity.geometry_bytes);
			if (frame++ % 15 == 0 || distance_changed)
			{
				wchar_t title[256]{};
				if (connected)
					swprintf_s(title, L"%ls | F7 Overview / F8 Junction | LOD %hs (F5/F6)",
						outlands_title, chunk_distance_name(terrain.chunk_distance()));
				else
					swprintf_s(title, L"Outlands Terrain LOD | Chunk Distance %hs (F5 less / F6 more) | Resident near %u mid %u | X %.0f Z %.0f | WASD / Arrows / Shift / PgUp-PgDn / Esc",
						chunk_distance_name(terrain.chunk_distance()), activity.resident[near_tier], activity.resident[mid_tier], camera.x, camera.z);
				SetWindowTextW(window, title);
			}
		}
		record(log, "terrain_lod_preview_stop", "frames", frame, "result", result);
	}
	if (gfx.context)
		gfx.context->ClearState();
	terrain.release();
	if (IsWindow(window))
		DestroyWindow(window);
	UnregisterClassW(window_class, instance);
	return result;
}

int run_window(HINSTANCE instance, int show, bool scalable, std::ofstream& log)
{
	FixtureMap map;
	if (!load_map(map, scalable, log))
		return 2;

	WNDCLASSW wc{};
	wc.lpfnWndProc = window_proc;
	wc.hInstance = instance;
	wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
	wc.lpszClassName = window_class;
	if (!RegisterClassW(&wc))
	{
		record(log, "window_failed", "register", GetLastError());
		return 2;
	}

	const DWORD style = WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
	RECT area{0, 0, 960, 540};
	AdjustWindowRect(&area, style, FALSE);
	HWND window = CreateWindowExW(0, window_class, window_title, style, CW_USEDEFAULT, CW_USEDEFAULT,
		area.right - area.left, area.bottom - area.top, nullptr, nullptr, instance, nullptr);
	if (!window)
	{
		record(log, "window_failed", "create", GetLastError());
		UnregisterClassW(window_class, instance);
		return 2;
	}

	Graphics gfx;
	if (!create_graphics(window, gfx, log))
	{
		DestroyWindow(window);
		UnregisterClassW(window_class, instance);
		return 2;
	}

	StreamState stream;
	CDB::COLLIDER collider;
	Camera camera(map);
	ShowWindow(window, show);
	Clock::time_point last_frame = Clock::now();
	const float max_flight_speed = scalable ? scalable_flight_speed : flight_speed;
	record(log, "session_start", "version", XRAY_MT_VERSION, "x", camera.position.x, "z", camera.position.z,
		"heading", "+x", "walk_mps", walk_speed, "flight_mps", max_flight_speed,
		"parents", map.parent_count, "chunks", map.regions.size(), "resident_slot_limit", resident_slots,
		"cpu_jobs", 1, "uploads_per_frame", 1, "retires_per_frame", 1);

	int result = 0;
	bool running = true;
	unsigned frame = 0;
	const Region* last_region = nullptr;
	bool previous_active = false;
	bool movement_blocked = false;
	unsigned slow_frames = 0;
	double worst_active_ms = 0;
	while (running)
	{
		MSG message{};
		while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
		{
			if (message.message == WM_QUIT)
			{
				running = false;
				break;
			}
			TranslateMessage(&message);
			DispatchMessageW(&message);
		}
		if (!running)
			break;

		const bool focused = GetForegroundWindow() == window;
		if (focused && down(VK_ESCAPE))
			break;

		const auto now = Clock::now();
		const double interval_ms = std::chrono::duration<double, std::milli>(now - last_frame).count();
		const float dt = static_cast<float>(std::min(interval_ms * 0.001, 0.05));
		last_frame = now;
		++frame;
		const bool active = focused && !IsIconic(window);
		if (active && previous_active)
		{
			worst_active_ms = std::max(worst_active_ms, interval_ms);
			if (interval_ms > slow_frame_ms && ++slow_frames <= slow_frame_log_limit)
				record(log, "slow_frame", "frame", frame, "interval_ms", interval_ms, "x", camera.position.x);
		}
		previous_active = active;

		const auto key = [active](int code) { return int(active && down(code)); };
		camera.yaw += (key(VK_LEFT) - key(VK_RIGHT)) * dt * 1.5f;
		camera.pitch = std::clamp(camera.pitch + (key(VK_UP) - key(VK_DOWN)) * dt, -1.4f, 1.4f);
		const float heading_x = std::cos(camera.yaw), heading_z = std::sin(camera.yaw);
		float forward = float(key('W') - key('S'));
		float strafe = float(key('D') - key('A'));
		if (forward && strafe)
		{
			forward *= 0.70710678f;
			strafe *= 0.70710678f;
		}
		const bool toggle_flight = key('F') && !camera.flight_key;
		camera.flight_key = key('F') != 0;
		float ground_y = 0.f;
		if (toggle_flight && (!camera.flying ||
			camera.ground_at(map, collider, camera.position.x, camera.position.z, ground_y)))
		{
			camera.flying = !camera.flying;
			camera.position.y = ground_y + eye_height + (camera.flying ? 10.f : 0.f);
			record(log, "mode", camera.flying ? "flight" : "walk", "frame", frame, "x", camera.position.x);
		}

		const float speed = camera.flying ? max_flight_speed : walk_speed;
		const float vx = (forward * heading_x + strafe * heading_z) * speed;
		const float vz = (forward * heading_z - strafe * heading_x) * speed;
		const Fvector stream_look = scalable ? Fvector{heading_x, 0, heading_z} : Fvector{};
		stream.update(map, gfx, log, frame, camera.position, vx, vz, stream_look);

		const auto step = evaluate_movement(map, camera, collider, vx, vz, dt);
		const bool blocked = !step.allowed && (step.x != camera.position.x || step.z != camera.position.z);
		if (blocked && !movement_blocked)
			record(log, "movement_blocked", "frame", frame, "x", camera.position.x, "z", camera.position.z,
				"target_x", step.x, "target_z", step.z, "reason", step.unready ? "region_unready" : "no_resident_ground",
				"region", step.unready ? step.unready->spec.name.c_str() : "none");
		movement_blocked = blocked;
		if (camera.flying)
			camera.position.y = std::clamp(camera.position.y + (key(VK_PRIOR) - key(VK_NEXT)) * 22.f * dt,
				eye_height, 90.f);
		if (step.allowed)
		{
			camera.position.x = step.x;
			camera.position.z = step.z;
			if (!camera.flying)
				camera.position.y = step.ground + eye_height;
			const auto* current = region_at(map, step.x, step.z);
			if (current && current != last_region)
			{
				record(log, last_region ? "cross" : "enter", current->spec.name, "frame", frame, "x", step.x, "z", step.z,
					"mode", camera.flying ? "flight" : "walk");
				last_region = current;
			}
		}

		if (key('P') && !camera.probe_key)
		{
			for (const auto& region : map.regions)
			{
				const auto area = region->spec.bounds;
				const float center_x = float((area.x.min + area.x.max) * 0.5);
				const float center_z = float((area.z.min + area.z.max) * 0.5);
				const bool hit = camera.ground_at(map, collider, center_x, center_z, ground_y);
				record(log, "probe", region->spec.name, "frame", frame,
					"render_resident", int(bool(region->vertices)), "collision_ray_hit", int(hit));
			}
		}
		camera.probe_key = key('P') != 0;

		if (IsIconic(window))
		{
			Sleep(30);
			continue;
		}

		const float look = std::cos(camera.pitch);
		const auto eye = XMVectorSet(camera.position.x, camera.position.y, camera.position.z, 1.f);
		const auto direction = XMVectorSet(look * heading_x, std::sin(camera.pitch), look * heading_z, 0.f);
		const auto view = XMMatrixLookToLH(eye, direction, XMVectorSet(0, 1, 0, 0));
		const auto projection = XMMatrixPerspectiveFovLH(XMConvertToRadians(65.f), 960.f / 540.f, 0.1f, 360.f);
		BoundingFrustum camera_frustum, world_frustum;
		BoundingFrustum::CreateFromMatrix(camera_frustum, projection);
		camera_frustum.Transform(world_frustum, XMMatrixInverse(nullptr, view));
		XMFLOAT4X4 view_projection;
		XMStoreFloat4x4(&view_projection, XMMatrixMultiply(view, projection));
		gfx.context->UpdateSubresource(gfx.view_projection.Get(), 0, nullptr, &view_projection, 0, 0);

		constexpr float sky[]{0.20f, 0.28f, 0.36f, 1.f};
		gfx.context->ClearRenderTargetView(gfx.target.Get(), sky);
		gfx.context->ClearDepthStencilView(gfx.depth.Get(), D3D11_CLEAR_DEPTH, 1.f, 0);
		constexpr UINT stride = sizeof(Vertex), offset = 0;
		unsigned resident_count = 0;
		for (const auto& region : map.regions)
		{
			if (!region->vertices)
				continue;
			++resident_count;
			if (!within_view(*region, world_frustum))
				continue;
			gfx.context->IASetVertexBuffers(0, 1, region->vertices.GetAddressOf(), &stride, &offset);
			gfx.context->Draw(region->vertex_count, 0);
			region->last_draw_frame = frame;
			if (!region->submitted)
			{
				region->submitted = true;
				record(log, "draw_submitted", region->spec.name, "frame", frame, "vertices", region->vertex_count);
			}
		}
		ID3D11Buffer* unbound = nullptr;
		gfx.context->IASetVertexBuffers(0, 1, &unbound, &stride, &offset);

		const HRESULT presented = gfx.swap_chain->Present(1, 0);
		if (FAILED(presented))
		{
			record(log, "present_failed", "frame", frame, presented);
			result = 2;
			break;
		}
		if (presented == DXGI_STATUS_OCCLUDED)
			Sleep(30);
		if (presented == S_OK)
		{
			for (const auto& region : map.regions)
				if (region->last_draw_frame == frame && !region->presented)
				{
					region->presented = true;
					record(log, "draw_presented", region->spec.name, "parent", region->spec.parent, "frame", frame,
						"vertices", region->vertex_count);
				}
		}

		if (frame == 1 || frame % 15 == 0)
		{
			wchar_t title[256]{};
			if (scalable)
				swprintf_s(title, L"%ls | %ls X%.1f Y%.1f Z%.1f | %u/%zu resident | WASD / Arrows / F / PgUp-PgDn / P / Esc",
					window_title, camera.flying ? L"Flight" : L"Walk", camera.position.x, camera.position.y, camera.position.z,
					resident_count, map.regions.size());
			else
				swprintf_s(title, L"%ls | %ls X%.1f Y%.1f | W %ls | E %ls | WASD / Arrows / F / PgUp-PgDn / P / Esc",
					window_title, camera.flying ? L"Flight" : L"Walk", camera.position.x, camera.position.y,
					residency_label(map.regions[0]->state), residency_label(map.regions[1]->state));
			SetWindowTextW(window, title);
		}
	}

	gfx.context->ClearState();
	stream.shutdown(map, log, frame, camera.position);
	record(log, "session_stop", "frame", frame, "x", camera.position.x, "z", camera.position.z, "result", result,
		"worst_active_frame_ms", worst_active_ms, "slow_frames", slow_frames, "slow_threshold_ms", slow_frame_ms,
		"peak_resident", stream.peak_resident, "peak_pending", stream.peak_pending,
		"peak_app_vertex_bytes", stream.peak_vertex_bytes, "budget_deferrals", stream.budget_deferrals);
	if (IsWindow(window))
		DestroyWindow(window);
	UnregisterClassW(window_class, instance);
	return result;
}

LONG WINAPI timed_unhandled_filter(EXCEPTION_POINTERS*)
{
	TerminateProcess(GetCurrentProcess(), 3);
	return EXCEPTION_EXECUTE_HANDLER;
}

int run_portable_terrain_check(const std::wstring& path)
{
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
	std::ofstream log("rsg-streaming-portable-terrain-check.log", std::ios::trunc);
	if (!log)
		return 2;
	if (path.empty())
	{
		log << "usage: -rsg_streaming_portable_terrain_check <package.wmt>\n";
		return 2;
	}

	portable_terrain::Reader reader;
	const auto status = reader.open(std::filesystem::path(path));
	if (status != portable_terrain::Status::ok)
	{
		record(log, "portable_terrain_open_failed", "status", static_cast<int>(status));
		return 2;
	}
	const auto& index = *reader.index();
	portable_terrain::Cell cell;
	if (reader.read_cell(index.last, cell) != portable_terrain::Status::ok ||
		reader.read_cell(index.first, cell) != portable_terrain::Status::ok)
	{
		record(log, "portable_terrain_seek_failed");
		return 2;
	}
	const auto width = std::int64_t(index.last.x) - index.first.x + 1;
	const auto height = std::int64_t(index.last.z) - index.first.z + 1;
	const auto samples = (width * portable_terrain::quads_per_side + 1) * (height * portable_terrain::quads_per_side + 1);
	record(log, "portable_terrain_verified", "version", XRAY_MT_VERSION,
		"cells", index.cell_count, "unique_samples", samples, "triangles", index.cell_count * portable_terrain::triangle_count,
		"origin_x", index.origin_x, "origin_z", index.origin_z,
		"first_x", index.first.x, "first_z", index.first.z, "last_x", index.last.x, "last_z", index.last.z);
	log.flush();
	return log ? 0 : 2;
}

bool same_cell(portable_terrain::CellId a, portable_terrain::CellId b)
{
	return a.x == b.x && a.z == b.z;
}

std::optional<float> portable_ground(CDB::COLLIDER& collider, const CDB::MODEL& model,
	const portable_terrain::Cell& cell, double x, double z, int triangle, float top, float range)
{
	const Fvector origin{float(x - cell.origin_x), top, float(z - cell.origin_z)};
	const Fvector down{0.f, -1.f, 0.f};
	// Query all front faces. At a diagonal, CDB traversal order can return both faces.
	// The package's owner chooses the required ID before we query the native tree.
	collider.ray_options(CDB::OPT_CULL);
	collider.ray_query(&model, origin, down, range);
	for (const auto& hit : collider.r_vec())
	{
		if (hit.id != triangle)
			continue;
		const auto& indices = cell.triangles[triangle];
		const auto& a = cell.vertices[indices[0]];
		const auto& b = cell.vertices[indices[1]];
		const auto& c = cell.vertices[indices[2]];
		const double bx = b.x - a.x, bz = b.z - a.z;
		const double cx = c.x - a.x, cz = c.z - a.z;
		const double px = x - cell.origin_x - a.x, pz = z - cell.origin_z - a.z;
		const double area = bx * cz - bz * cx;
		const double u = (px * cz - pz * cx) / area;
		const double v = (bx * pz - bz * px) / area;
		const double expected = a.y + u * (double(b.y) - a.y) + v * (double(c.y) - a.y);
		return std::abs(double(origin.y) - hit.range - expected) <= 0.002 ?
			std::optional<float>(origin.y - hit.range) : std::nullopt;
	}
	return {};
}

int check_portable_collision(portable_terrain::Reader& reader, std::ofstream& log)
{
	using namespace portable_terrain;
	const auto& index = *reader.index();
	struct Probe
	{
		const char* name;
		double x;
		TriangleId owner;
	};
	constexpr double z = -103.5;
	constexpr Probe probes[]{
		{"west", -2251., {{-1, 0}, 115}},
		{"seam_east_owner", -2250., {{0, 0}, 2}},
		{"east_diagonal", -2249.5, {{0, 0}, 2}},
		{"east", -2249., {{0, 0}, 3}},
		{"west_reload", -2251., {{-1, 0}, 115}},
	};
	std::unique_ptr<CDB::MODEL> model;
	CDB::COLLIDER collider;
	Cell cell;
	unsigned loads = 0, retires = 0;
	float top = 0.f, range = 0.f;
	float west_height = 0.f, west_edge_height = 0.f;
	const auto retire = [&]()
	{
		model.reset();
		++retires;
		record(log, "portable_collision_retired", "cell_x", cell.id.x, "cell_z", cell.id.z, "resident", 0);
	};
	for (const auto& probe : probes)
	{
		const auto owner = index.owner(probe.x, z);
		if (!owner || !same_cell(owner->cell, probe.owner.cell) || owner->index != probe.owner.index)
		{
			record(log, "portable_collision_owner_failed", probe.name);
			return 2;
		}
		if (!model || !same_cell(cell.id, owner->cell))
		{
			if (model)
				retire();
			const auto status = reader.read_cell(owner->cell, cell);
			if (status != Status::ok)
			{
				record(log, "portable_collision_read_failed", probe.name, "status", static_cast<int>(status));
				return 2;
			}
			std::array<Fvector, vertex_count> vertices;
			std::array<CDB::TRI, triangle_count> triangles{};
			float min_y = cell.vertices.front().y;
			float max_y = min_y;
			for (size_t i = 0; i < cell.vertices.size(); ++i)
			{
				const auto& p = cell.vertices[i];
				if (!has_coordinate(p.y))
				{
					record(log, "portable_collision_height_out_of_range", probe.name, "vertex", i);
					return 2;
				}
				min_y = (std::min)(min_y, p.y);
				max_y = (std::max)(max_y, p.y);
				vertices[i].set(p.x, p.y, p.z);
			}
			top = max_y + 4.f;
			range = top - min_y + 4.f;
			for (size_t i = 0; i < cell.triangles.size(); ++i)
				std::copy(cell.triangles[i].begin(), cell.triangles[i].end(), triangles[i].verts);
			model = std::make_unique<CDB::MODEL>();
			model->build(vertices.data(), vertex_count, triangles.data(), triangle_count);
			const auto bytes = model->memory();
			if (!bytes)
			{
				record(log, "portable_collision_build_failed", probe.name);
				return 2;
			}
			++loads;
			record(log, "portable_collision_loaded", "cell_x", cell.id.x, "cell_z", cell.id.z, "resident", 1,
				"vertices", model->get_verts_count(), "triangles", model->get_tris_count(), "native_bytes", bytes);
		}
		const auto height = portable_ground(collider, *model, cell, probe.x, z, owner->index, top, range);
		if (!height)
		{
			record(log, "portable_collision_ray_failed", probe.name, "triangle", owner->index, "hits", collider.r_count());
			return 2;
		}
		record(log, "portable_collision_hit", probe.name, "x", probe.x, "z", z, "y", *height,
			"cell_x", owner->cell.x, "cell_z", owner->cell.z, "triangle", owner->index);
		if (&probe == std::begin(probes))
		{
			west_height = *height;
			// Check the retiring model touches the same seam at the same height.
			const auto edge = portable_ground(collider, *model, cell, -2250., z, 115, top, range);
			if (!edge)
			{
				record(log, "portable_collision_west_edge_failed", "hits", collider.r_count());
				return 2;
			}
			west_edge_height = *edge;
			const Fvector below{float(probe.x - cell.origin_x), top - range, float(z - cell.origin_z)};
			const Fvector down{0.f, -1.f, 0.f};
			collider.ray_query(model.get(), below, down, range);
			if (collider.r_count())
			{
				record(log, "portable_collision_unexpected_hit_below_terrain", "hits", collider.r_count());
				return 2;
			}
		}
		if ((probe.x == -2250. && std::abs(*height - west_edge_height) > 0.001f) ||
			(&probe == std::end(probes) - 1 && *height != west_height))
		{
			record(log, "portable_collision_height_changed", probe.name);
			return 2;
		}
	}
	retire();
	if (loads != 3 || retires != 3)
	{
		record(log, "portable_collision_residency_failed", "loads", loads, "retires", retires);
		return 2;
	}
	record(log, "portable_collision_verified", "version", XRAY_MT_VERSION, "cells", index.cell_count,
		"loads", loads, "retires", retires, "peak_resident", 1, "west_edge_y", west_edge_height);
	return log ? 0 : 2;
}

bool matches_log_path(const std::filesystem::path& input, const std::filesystem::path& output)
{
	if (input.empty())
		return false;

	std::error_code error;
	const auto absolute_input = std::filesystem::absolute(input, error).lexically_normal();
	if (!error)
	{
		const auto absolute_output = std::filesystem::absolute(output, error).lexically_normal();
		if (!error && _wcsicmp(absolute_input.c_str(), absolute_output.c_str()) == 0)
			return true;
	}
	return std::filesystem::equivalent(input, output, error);
}

int run_portable_ne_pair_check(const PortablePaths& paths)
{
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
	const std::filesystem::path log_path(L"rsg-streaming-portable-ne-pair-check.log");
	if (matches_log_path(paths[0], log_path) || matches_log_path(paths[1], log_path))
		return 2;

	std::ostringstream log;
	int result = 2;
	if (paths[0].empty() || paths[1].empty())
		log << "usage: -rsg_streaming_portable_ne_pair_check <fixture.wmt> <fixture.wml>\n";
	else
	{
		try
		{
			const std::filesystem::path full_path(paths[0]), proxy_path(paths[1]);
			log << "portable_ne_pair_cpu_check version " << XRAY_MT_VERSION << " wmt "
				<< std::quoted(full_path.u8string()) << " wml " << std::quoted(proxy_path.u8string()) << '\n';
			result = portable_ne_pair_check::run(full_path, proxy_path, log);
		}
		catch (const std::system_error& error)
		{
			log << "portable_ne_pair_filesystem_failed error " << error.code().value() << '\n';
		}
	}

	const auto bytes = log.str();
	if (!log || bytes.size() > (std::numeric_limits<DWORD>::max)())
		return 2;
	// Require a fresh evidence file. CREATE_NEW also protects existing aliases or links.
	const HANDLE output = CreateFileW(log_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
		FILE_ATTRIBUTE_NORMAL, nullptr);
	if (output == INVALID_HANDLE_VALUE)
		return 2;
	const auto size = static_cast<DWORD>(bytes.size());
	DWORD written = 0;
	const bool complete = WriteFile(output, bytes.data(), size, &written, nullptr) && written == size &&
		FlushFileBuffers(output);
	const bool closed = CloseHandle(output);
	return complete && closed ? result : 2;
}

int run_portable_world_lod_check(const PortablePaths& paths)
{
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
	const std::filesystem::path log_path("rsg-streaming-portable-world-lod-check.log");
	for (const auto& path : paths)
		if (matches_log_path(path, log_path))
			return 2;

	std::ofstream log(log_path, std::ios::trunc);
	if (!log)
		return 2;
	if (paths.front().empty())
	{
		record(log, "usage: -rsg_streaming_portable_world_lod_check <shard-1_0.wmt> <shard-1_0.wml> <shard-2_0.wmt> <shard-2_0.wml> <shard-3_0.wmt> <shard-3_0.wml>");
		return 2;
	}
	const std::array<portable_world_route::Files, 3> files{{
		{paths[0], paths[1]}, {paths[2], paths[3]}, {paths[4], paths[5]},
	}};
	record(log, "world_lod_cpu_route", "version", XRAY_MT_VERSION, "simulated_sample_delay", 1);
	log << std::setprecision(10);
	return portable_world_route::run(files, log);
}

int run_portable_lod_check(const std::wstring& full_path, const std::wstring& proxy_path, bool paged)
{
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
	const std::filesystem::path log_path(paged ? "rsg-streaming-portable-paged-lod-check.log" :
		"rsg-streaming-portable-lod-check.log");
	if (matches_log_path(full_path, log_path) || matches_log_path(proxy_path, log_path))
		return 2;
	std::ofstream log(log_path, std::ios::trunc);
	if (!log)
		return 2;
	if (full_path.empty() || proxy_path.empty())
	{
		record(log, paged ? "usage: -rsg_streaming_portable_paged_lod_check <corridor.wmt> <corridor.wml>" :
			"usage: -rsg_streaming_portable_lod_check <loners-ohio.wmt> <loners-ohio.wml>");
		return 2;
	}
	record(log, paged ? "paged_lod_cpu_route" : "lod_cpu_route", "version", XRAY_MT_VERSION, "simulated_sample_delay", 1);
	log << std::setprecision(10);
	return paged ? portable_paged_lod_route::run(full_path, proxy_path, log) :
		portable_lod_route::run(full_path, proxy_path, log);
}

int run_portable_collision_check(const std::wstring& path)
{
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
	constexpr const char* log_path = "rsg-streaming-portable-collision-check.log";
	const std::filesystem::path package(path);
	std::error_code error;
	if (!path.empty() && std::filesystem::equivalent(package, log_path, error))
		return 2;
	std::ofstream log(log_path, std::ios::trunc);
	if (!log)
		return 2;
	log << std::setprecision(10);
	if (path.empty())
	{
		record(log, "usage: -rsg_streaming_portable_collision_check <loners-ohio.wmt>");
		return 2;
	}
	portable_terrain::Reader reader;
	const auto status = reader.open(package);
	if (status != portable_terrain::Status::ok)
	{
		record(log, "portable_collision_open_failed", "status", static_cast<int>(status));
		return 2;
	}
	const auto& index = *reader.index();
	if (index.cell_count != 8 || index.origin_x != -2250 || index.origin_z != -106 ||
		!same_cell(index.first, {-2, 0}) || !same_cell(index.last, {1, 1}))
	{
		record(log, "portable_collision_wrong_pilot_package");
		return 2;
	}

	Debug._initialize(true);
	Debug.set_crashhandler([]() { TerminateProcess(GetCurrentProcess(), 3); });
	SetUnhandledExceptionFilter(timed_unhandled_filter);
	// Match the native collision fixtures' allocator/CPU initialization with FS mounting disabled.
	Core._initialize("rsg_streaming", nullptr, FALSE);
	const auto result = check_portable_collision(reader, log);
	Core._destroy();
	return result;
}
}

int run_prototype(HINSTANCE instance, int show, PrototypeMode mode, const PortablePaths& paths)
{
	if (mode == PrototypeMode::wm14_wall_intact_collision_check ||
		mode == PrototypeMode::wm14_open_crossing_collision_check)
		return rsg::wm14_wall_intact::diagnostic::Run(paths[0], paths[1],
			mode == PrototypeMode::wm14_open_crossing_collision_check);
	if (mode == PrototypeMode::portable_ne_pair_check)
		return run_portable_ne_pair_check(paths);
	if (mode == PrototypeMode::portable_world_lod_check)
		return run_portable_world_lod_check(paths);
	if (mode == PrototypeMode::portable_lod_check || mode == PrototypeMode::portable_paged_lod_check)
		return run_portable_lod_check(paths[0], paths[1], mode == PrototypeMode::portable_paged_lod_check);
	if (mode == PrototypeMode::portable_terrain_check)
		return run_portable_terrain_check(paths[0]);
	if (mode == PrototypeMode::portable_collision_check)
		return run_portable_collision_check(paths[0]);

	const bool gpu = mode == PrototypeMode::gpu_check;
	const bool timed = mode == PrototypeMode::gpu_timed_check;
	const bool outlands = mode == PrototypeMode::outlands_check;
	const bool visual = mode == PrototypeMode::visual_check;
	const bool pair = mode == PrototypeMode::pair_check;
	const bool full_collision = mode == PrototypeMode::full_collision_check;
	const bool matched = mode == PrototypeMode::matched_walk_check;
	const bool junction = mode == PrototypeMode::junction_check;
	const bool junction_bench = mode == PrototypeMode::junction_bench;
	const bool connected = mode == PrototypeMode::outlands_connected_3080_ti;
	const bool terrain_3080_ti = mode == PrototypeMode::terrain_lod_3080_ti || connected;
	const bool terrain = mode == PrototypeMode::terrain_lod || terrain_3080_ti;
	const bool terrain_bench = mode == PrototypeMode::terrain_lod_bench;
	const bool terrain_distance_check = mode == PrototypeMode::terrain_lod_distance_check;
	const bool offline = gpu || timed || outlands || visual || pair || full_collision || matched || junction || junction_bench || terrain_bench ||
		terrain_distance_check || mode == PrototypeMode::offline_check;
	const char* log_path = terrain_distance_check ? "rsg-streaming-terrain-lod-distance-check.log" :
		terrain_bench ? "rsg-streaming-terrain-lod-bench.log" :
		connected ? "rsg-streaming-outlands-connected.log" :
		terrain ? "rsg-streaming-terrain-lod.log" : junction_bench ? "rsg-streaming-junction-bench.log" :
		junction ? "rsg-streaming-junction-check.log" : matched ? "rsg-streaming-matched-walk-check.log" :
		full_collision ? "rsg-streaming-full-collision-check.log" : pair ? "rsg-streaming-pair-check.log" : visual ? "rsg-streaming-visual-check.log" :
		outlands ? "rsg-streaming-outlands-check.log" :
		timed ? "rsg-streaming-gpu-timed-check.log" : gpu ? "rsg-streaming-gpu-check.log" :
		offline ? "rsg-streaming-check.log" : "rsg-streaming.log";
	std::ofstream log(log_path, std::ios::trunc);
	if (!log)
	{
		if (!offline)
			MessageBoxW(nullptr, L"Could not open rsg-streaming.log in the working directory.", window_title, MB_ICONERROR);
		return 2;
	}

	if (offline)
		SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
	Debug._initialize(offline);
	if (timed || outlands || visual || pair || full_collision || matched || junction || junction_bench || terrain_bench || terrain_distance_check)
	{
		Debug.set_crashhandler([]() { TerminateProcess(GetCurrentProcess(), 3); });
		SetUnhandledExceptionFilter(timed_unhandled_filter);
	}
	// Initialise the engine allocator and collision dependencies without mounting
	// the stock file system or loading any stock maps, renderer assets or settings.
	Core._initialize("rsg_streaming", nullptr, FALSE);
	const int result = terrain_distance_check ? run_terrain_distance_check(log) :
		terrain_bench ? run_terrain_benchmark(log) :
		terrain ? run_terrain_window(instance, show, log, terrain_3080_ti ? rtx_3080_ti : rtx_3080, connected) :
		(junction || junction_bench) ? run_junction_check(log, junction_bench) : matched ? run_matched_walk_check(log) :
		full_collision ? run_full_collision_check(log) : pair ? run_pair_check(log) : visual ? run_visual_check(log) : outlands ? run_outlands_check(log) :
		timed ? run_gpu_timed_check(log) : gpu ? run_gpu_check(log) : offline ? check_map(log) :
		run_window(instance, show, mode == PrototypeMode::seventeen_regions, log);
	Core._destroy();
	if (result != 0)
	{
		record(log, "session_failed", result);
		if (!offline)
			MessageBoxW(nullptr, connected ? L"Outlands connected preview failed. See rsg-streaming-outlands-connected.log." :
				terrain ? L"Terrain preview failed. See rsg-streaming-terrain-lod.log." :
				L"Prototype startup or rendering failed. See rsg-streaming.log.", window_title, MB_ICONERROR);
	}
	return result;
}
}
#endif
