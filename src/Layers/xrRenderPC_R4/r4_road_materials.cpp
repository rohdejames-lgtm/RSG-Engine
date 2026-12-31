#include "stdafx.h"
#include "r4_road_materials.h"

#include <bcrypt.h>
#include <wrl/client.h>

#pragma comment(lib, "bcrypt.lib")

namespace rsg::road_visual
{
namespace
{
using Microsoft::WRL::ComPtr;

struct FixtureTexture
{
    Material material;
    const std::vector<std::uint8_t> RoadDds::* bytes;
    UINT dimension;
    const char* sha256;
    std::array<float, 3> tint;
};

constexpr std::array<FixtureTexture, 3> fixture{{
    {Material::pavement, &RoadDds::asphalt, 512,
        "03761d30e7874b91a2cc68b4a49aa0e9c3dd3abaec303724c95bf35859021da8", {1.f, 1.f, 1.f}},
    {Material::shoulder, &RoadDds::gravel, 256,
        "2f0c18b5d3cfb21bc73c35a4913297b352e0882b72501e87a8251b8f1c60d103", {0.71f, 0.70f, 0.66f}},
    {Material::daylight, &RoadDds::ground, 128,
        "74359a38df6f5485d22e5bb4d5ff6fd6a7bab95c0ad4a55a5c8450cecae7f623", {1.f, 1.f, 1.f}},
}};

constexpr UINT pixel_size = 4;
constexpr UINT payload_offset = 128;

std::size_t material_index(Material material) noexcept
{
    for (std::size_t index = 0; index < fixture.size(); ++index)
        if (fixture[index].material == material)
            return index;
    return fixture.size();
}

bool is_pinned_fixture(const FixtureTexture& spec, const std::vector<std::uint8_t>& bytes)
{
    const UINT payload_size = spec.dimension * spec.dimension * pixel_size;
    if (bytes.size() != payload_offset + payload_size)
        return false;

    // The offline fixture verified the entire legacy header and opaque alpha.
    // The full-file pin validates its exact layout and bytes before upload.
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        return false;
    std::array<UCHAR, 32> digest{};
    const auto result = BCryptHash(algorithm, nullptr, 0, const_cast<PUCHAR>(bytes.data()),
        static_cast<ULONG>(bytes.size()), digest.data(), static_cast<ULONG>(digest.size()));
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (result < 0)
        return false;

    constexpr char hex[] = "0123456789abcdef";
    for (std::size_t index = 0; index < digest.size(); ++index)
        if (spec.sha256[index * 2] != hex[digest[index] >> 4] ||
            spec.sha256[index * 2 + 1] != hex[digest[index] & 15])
            return false;
    return true;
}

bool is_flat_lq_pass(const SPass& pass)
{
    if (!pass.ps || !pass.ps->ps || !pass.vs || !pass.vs->vs ||
        !pass.state || !pass.state->state || !pass.constants || !pass.T ||
        (pass.gs && pass.gs->gs) || (pass.hs && pass.hs->sh) ||
        (pass.ds && pass.ds->sh) || (pass.cs && pass.cs->sh) ||
        pass.bus_aref || pass.vs->skinning != -1 ||
        pass.ps->cName != "deffer_base_flat" || pass.vs->cName != "deffer_base_flat")
        return false;

    const auto* base = pass.ps->constants.get("s_base");
    const auto* sampler = pass.ps->constants.get("smp_base");
    if (!pass.ps->bus_base || !base || base->type != RC_dx10texture || !sampler || sampler->type != RC_sampler ||
        base->samp.index >= CBackend::mtMaxPixelShaderTextures ||
        sampler->samp.index >= D3D_COMMONSHADER_SAMPLER_SLOT_COUNT ||
        base->samp.index != pass.ps->bus_base_t || sampler->samp.index != pass.ps->bus_base_s ||
        pass.T->size() != 1 || pass.T->front().first != base->samp.index || !pass.T->front().second)
        return false;

    D3D_SAMPLER_DESC samplers[D3D_COMMONSHADER_SAMPLER_SLOT_COUNT]{};
    bool used[D3D_COMMONSHADER_SAMPLER_SLOT_COUNT]{};
    const auto& state = pass.state->state_code;
    state.UpdateDesc(samplers, used, CTexture::rstPixel);
    const auto slot = sampler->samp.index;
    constexpr u32 missing = 0xffffffffu;
    return used[slot] && samplers[slot].AddressU == D3D_TEXTURE_ADDRESS_WRAP &&
        samplers[slot].AddressV == D3D_TEXTURE_ADDRESS_WRAP &&
        state.get_RS(D3DRS_ZFUNC, missing) == D3DCMP_LESSEQUAL &&
        state.get_RS(D3DRS_ZWRITEENABLE, missing) == TRUE &&
        state.get_RS(D3DRS_ALPHABLENDENABLE, missing) == FALSE &&
        state.get_RS(D3DRS_STENCILENABLE, missing) == TRUE &&
        state.get_RS(D3DRS_STENCILFUNC, missing) == D3DCMP_ALWAYS &&
        state.get_RS(D3DRS_STENCILMASK, missing) == 0xff &&
        state.get_RS(D3DRS_STENCILWRITEMASK, missing) == 0x7f &&
        state.get_RS(D3DRS_STENCILFAIL, missing) == D3DSTENCILOP_KEEP &&
        state.get_RS(D3DRS_STENCILPASS, missing) == D3DSTENCILOP_REPLACE &&
        state.get_RS(D3DRS_STENCILZFAIL, missing) == D3DSTENCILOP_KEEP &&
        state.get_RS(D3DRS_STENCILREF, missing) == 0x01;
}

HRESULT upload(const FixtureTexture& spec, const std::vector<std::uint8_t>& bytes, ref_texture& texture)
{
    // .52 dx10Texture.cpp maps the pinned legacy BGRA masks to B8G8R8A8_UNORM.
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = desc.Height = spec.dimension;
    desc.MipLevels = desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    const UINT row_pitch = spec.dimension * pixel_size;
    const UINT payload_size = row_pitch * spec.dimension;
    const D3D11_SUBRESOURCE_DATA data{bytes.data() + payload_offset, row_pitch, payload_size};
    ComPtr<ID3D11Texture2D> surface;
    HRESULT result = HW.pDevice->CreateTexture2D(&desc, &data, surface.GetAddressOf());
    if (FAILED(result))
        return result;

    ComPtr<ID3D11ShaderResourceView> view;
    result = HW.pDevice->CreateShaderResourceView(surface.Get(), nullptr, view.GetAddressOf());
    if (FAILED(result))
        return result;

    texture._set(xr_new<CTexture>());
    texture->set_name(texture_alias(spec.material).data());
    texture->view_set(surface.Get(), view.Get());
    texture->flags.MemoryUsage = payload_size;
    texture->flags.bLoaded = true;
    texture->bNoEvict = true;
    texture->PostLoad();
    return S_OK;
}
}

HRESULT R4RoadMaterials::create(const RoadDds& bytes, const ref_shader& donor)
{
    if (!HW.pDevice || !DEV || elements_[0])
        return E_UNEXPECTED;
    if (!donor || !(donor->dwFlags & xr_resource_flagged::RF_REGISTERED))
        return E_INVALIDARG;
    const auto& source = donor->E[SE_R2_NORMAL_LQ];
    if (!source || source->passes.size() != 1 || !source->passes[0] || !is_flat_lq_pass(*source->passes[0]))
        return E_INVALIDARG;

    for (const auto& spec : fixture)
        if (!is_pinned_fixture(spec, bytes.*spec.bytes))
            return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);

    const SPass& stock = *source->passes[0];
    std::array<ref_selement, fixture.size()> candidate;
    for (std::size_t index = 0; index < fixture.size(); ++index)
    {
        const auto& spec = fixture[index];
        ref_texture texture;
        const HRESULT result = upload(spec, bytes.*spec.bytes, texture);
        if (FAILED(result))
            return result;

        const ref_texture_list list(xr_new<STextureList>());
        list->emplace_back(stock.ps->bus_base_t, texture);
        const ref_pass pass(xr_new<SPass>());
        pass->state = stock.state;
        pass->vs = stock.vs;
        pass->ps = stock.ps;
        pass->gs = stock.gs;
        pass->hs = stock.hs;
        pass->ds = stock.ds;
        pass->cs = stock.cs;
        pass->constants = stock.constants;
        pass->T = list;
        pass->C = stock.C;
#ifdef _EDITOR
        pass->M = stock.M;
#endif
        candidate[index]._set(xr_new<ShaderElement>());
        candidate[index]->flags = source->flags;
        candidate[index]->passes.push_back(pass);
    }

    elements_.swap(candidate);
    return S_OK;
}

bool R4RoadMaterials::draw(Material material, Draw submit, void* data)
{
    const auto index = material_index(material);
    if (!submit || index == fixture.size() || !elements_[index])
        return false;

    auto& commands = RCache;
    if (commands.context_id != CHW::IMM_CTX_ID)
        return false;

    // Native backend tables cache raw texture, list and SRV pointers. Unbind
    // while the set owns them, including when the draw callback throws.
    struct Unbind final
    {
        CBackend& commands;
        CTexture* texture;
        ~Unbind() { commands.unbind_texture(texture); }
    } unbind{commands, elements_[index]->passes[0]->T->front().second._get()};

    commands.set_Element(elements_[index]);
    commands.apply_lmaterial();
    submit(commands, data);
    return true;
}

void R4RoadMaterials::clear()
{
    for (auto& element : elements_)
        element._set(nullptr);
}

std::optional<std::array<float, 3>> R4RoadMaterials::recipe_tint(Material material) noexcept
{
    const auto index = material_index(material);
    if (index == fixture.size())
        return std::nullopt;
    return fixture[index].tint;
}
}
