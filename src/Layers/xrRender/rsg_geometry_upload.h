#pragma once

#include "rsg_geometry_window.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <utility>

namespace rsg_geometry
{
struct GpuStaticVisual
{
	Microsoft::WRL::ComPtr<ID3D11Buffer> vertices;
	Microsoft::WRL::ComPtr<ID3D11Buffer> indices;
	std::uint32_t index_count = 0;
	std::uint32_t stride = 0;
};

inline HRESULT upload_static_visual(ID3D11Device& device, const StaticVisual& visual, GpuStaticVisual& result)
{
	constexpr std::size_t gpu_budget = 2 * 1024 * 1024;
	if (visual.vertices.empty() || visual.indices.empty() || visual.vertices.size() > gpu_budget ||
		visual.indices.size() > gpu_budget - visual.vertices.size())
		return E_INVALIDARG;

	GpuStaticVisual candidate;
	D3D11_BUFFER_DESC desc{};
	desc.Usage = D3D11_USAGE_IMMUTABLE;
	desc.ByteWidth = static_cast<UINT>(visual.vertices.size());
	desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
	const D3D11_SUBRESOURCE_DATA vertices{visual.vertices.data(), 0, 0};
	HRESULT status = device.CreateBuffer(&desc, &vertices, candidate.vertices.GetAddressOf());
	if (FAILED(status))
		return status;
	desc.ByteWidth = static_cast<UINT>(visual.indices.size());
	desc.BindFlags = D3D11_BIND_INDEX_BUFFER;
	const D3D11_SUBRESOURCE_DATA indices{visual.indices.data(), 0, 0};
	status = device.CreateBuffer(&desc, &indices, candidate.indices.GetAddressOf());
	if (FAILED(status))
		return status;

	candidate.index_count = visual.index_count;
	candidate.stride = visual.stride;
	result = std::move(candidate);
	return S_OK;
}
}
