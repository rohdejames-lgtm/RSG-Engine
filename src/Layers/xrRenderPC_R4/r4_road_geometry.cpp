#include "stdafx.h"

#pragma warning(push)
#pragma warning(disable:4995)
#include "r4_road_geometry.h"
#include "../xrRenderDX10/dx10BufferUtils.h"
#include <bcrypt.h>
#include <iterator>
#include <new>
#include <string_view>
#include <utility>
#include <wrl/client.h>
#pragma warning(pop)

#pragma comment(lib, "bcrypt.lib")

namespace rsg::road_visual
{
namespace
{
using Microsoft::WRL::ComPtr;

struct Fixture
{
    std::size_t size;
    std::string_view digest;
};

constexpr std::array<Fixture, road_cell_count> fixtures{{
    {16768, "f80673453df2946d4b0b22deb2f3fab52cc26752eb092090bd1c090fcac0654b"},
    {24966, "e59b1b7c41f7e7cdf69212336b52afad081378a3e6dd98e85c374e621a5ae590"},
}};

bool matches_fixture(const std::vector<std::uint8_t>& bytes, const Fixture& fixture)
{
    if (bytes.size() != fixture.size)
        return false;

    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        return false;
    std::array<UCHAR, 32> digest{};
    const auto status = BCryptHash(algorithm, nullptr, 0, const_cast<PUCHAR>(bytes.data()),
        static_cast<ULONG>(bytes.size()), digest.data(), static_cast<ULONG>(digest.size()));
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (status < 0)
        return false;

    constexpr char hex[] = "0123456789abcdef";
    for (std::size_t i = 0; i < digest.size(); ++i)
        if (fixture.digest[i * 2] != hex[digest[i] >> 4] || fixture.digest[i * 2 + 1] != hex[digest[i] & 15])
            return false;
    return true;
}

constexpr D3DVERTEXELEMENT9 vertex_declaration[] = {
    {0, 0, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0},
    {0, 12, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_NORMAL, 0},
    {0, 16, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TANGENT, 0},
    {0, 20, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_BINORMAL, 0},
    {0, 24, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR, 0},
    {0, 28, D3DDECLTYPE_SHORT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0},
    D3DDECL_END()
};

template<class T>
HRESULT upload_immutable(const std::vector<T>& data, UINT binding, ComPtr<ID3D11Buffer>& out)
{
    // The CPU packer bounds all vectors by 693 corners before upload.
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = static_cast<UINT>(data.size() * sizeof(T));
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = binding;
    D3D11_SUBRESOURCE_DATA initial{};
    initial.pSysMem = data.data();
    const HRESULT status = HW.pDevice->CreateBuffer(&desc, &initial, out.GetAddressOf());
    return SUCCEEDED(status) && !out ? E_FAIL : status;
}

struct GpuChunk
{
    Material material;
    ComPtr<ID3D11Buffer> vertices;
    ComPtr<ID3D11Buffer> indices;
    std::uint32_t vertex_count;
    std::uint32_t index_count;
};

struct GpuCell
{
    std::array<double, 3> origin{};
    std::vector<GpuChunk> children;
};
}

struct R4RoadGeometry::State
{
    ComPtr<ID3DBlob> signature;
    SDeclaration declaration;
    std::array<GpuCell, road_cell_count> cells;
};

R4RoadGeometry::R4RoadGeometry() = default;
R4RoadGeometry::~R4RoadGeometry() = default;

HRESULT R4RoadGeometry::create(const RoadOgfPair& bytes, ID3DBlob* signature)
try
{
    if (state_ || !HW.pDevice)
        return E_UNEXPECTED;
    if (!signature || !signature->GetBufferPointer() || !signature->GetBufferSize())
        return E_INVALIDARG;

    for (std::size_t i = 0; i < fixtures.size(); ++i)
        if (!matches_fixture(bytes[i], fixtures[i]))
            return E_INVALIDARG;

    std::array<R4PackedCell, road_cell_count> packed{};
    for (std::size_t i = 0; i < packed.size(); ++i)
    {
        const auto decoded = decode(bytes[i]);
        if (!decoded)
            return E_INVALIDARG;
        auto cell = pack_r4_cell(*decoded, static_cast<unsigned>(i));
        if (!cell)
            return E_INVALIDARG;
        packed[i] = std::move(*cell);
    }

    auto staged = std::make_unique<State>();
    staged->signature = signature;
    auto& decl = staged->declaration;
    decl.dcl_code.assign(std::begin(vertex_declaration), std::end(vertex_declaration));
    dx10BufferUtils::ConvertVertexDeclaration(decl.dcl_code, decl.dx10_dcl_code);
    auto& layout = decl.vs_to_layout[signature];
    HRESULT status = HW.pDevice->CreateInputLayout(decl.dx10_dcl_code.data(),
        static_cast<UINT>(decl.dx10_dcl_code.size() - 1), signature->GetBufferPointer(),
        signature->GetBufferSize(), &layout);
    if (FAILED(status) || !layout)
        return FAILED(status) ? status : E_FAIL;

    for (std::size_t i = 0; i < packed.size(); ++i)
    {
        auto& gpu = staged->cells[i];
        const auto& cpu = packed[i];
        gpu.origin = cpu.origin;
        gpu.children.reserve(cpu.children.size());
        for (const auto& child : cpu.children)
        {
            GpuChunk chunk{child.material, {}, {}, static_cast<std::uint32_t>(child.vertices.size()),
                static_cast<std::uint32_t>(child.indices.size())};
            status = upload_immutable(child.vertices, D3D11_BIND_VERTEX_BUFFER, chunk.vertices);
            if (FAILED(status))
                return status;
            status = upload_immutable(child.indices, D3D11_BIND_INDEX_BUFFER, chunk.indices);
            if (FAILED(status))
                return status;
            gpu.children.push_back(std::move(chunk));
        }
    }

    state_ = std::move(staged);
    return S_OK;
}
catch (const std::bad_alloc&)
{
    return E_OUTOFMEMORY;
}

SDeclaration* R4RoadGeometry::declaration() const noexcept
{
    return state_ ? &state_->declaration : nullptr;
}

std::optional<R4RoadGeometry::ChunkView> R4RoadGeometry::chunk(std::size_t cell, std::size_t child) const noexcept
{
    if (!state_ || cell >= state_->cells.size() || child >= state_->cells[cell].children.size())
        return std::nullopt;
    const auto& gpu = state_->cells[cell];
    const auto& chunk = gpu.children[child];
    return ChunkView{chunk.material, chunk.vertices.Get(), chunk.indices.Get(), chunk.vertex_count,
        chunk.index_count, gpu.origin};
}

void R4RoadGeometry::clear() noexcept
{
    state_.reset();
}
}
