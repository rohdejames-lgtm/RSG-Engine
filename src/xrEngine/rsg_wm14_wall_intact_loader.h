#pragma once

#include "rsg_wm14_preview_owner_envelope.h"
#include "xrLevel.h"
#include "../xrCore/stream_reader.h"
#include <cstring>
#include <optional>

namespace rsg_wm14_preview
{
struct Input
{
    LPCSTR name;
    u32 size;
    std::string_view sha256;
};

enum InputIndex : size_t { cform, level_stream, geom, geomx, wmt, wml, input_count };

inline constexpr std::array<Input, input_count> cohort{{
    {"level.cform", 770633516, "CBE6B3896FE7C399895D8FD3BE66492F24E43FB1454E660D0F068A030A494C3B"},
    {"level", 374669280, "3E94F04C451BF5DA4CB4CF1DA02FF5291C1310293611400FC3A276477FF4C878"},
    {"level.geom", 1364234364, "A0F6F4E65421C3382ED1D3B5E7AE4E454DA12D379BE2C320838F39644421E940"},
    {"level.geomx", 206227796, "A4FA22C644AA12C7C54A7F57DCFC160DEAC78A765130A1C28DE5130512530C8F"},
    {"level.wmt", 14112, "455AEB35942C3624EFF990FF4FF2D7E2FA14E313D413A98B8788B6A27AC4C14E"},
    {"level.wml", 6432, "C7EBA735C58E89CD0C305EBC87D6F77E10508A4E2899F1F88175BB08C5E19F3D"},
}};

struct Mapping
{
    HANDLE handle = nullptr;

    Mapping() = default;
    Mapping(const Mapping&) = delete;
    Mapping& operator=(const Mapping&) = delete;
    ~Mapping() { if (handle) CloseHandle(handle); }
};

struct View
{
    void* data;

    explicit View(const Mapping* mapping)
        : data(mapping && mapping->handle ? MapViewOfFile(mapping->handle, FILE_MAP_READ, 0, 0, 0) : nullptr)
    {}
    View(const View&) = delete;
    View& operator=(const View&) = delete;
    ~View() { if (data) UnmapViewOfFile(data); }
};

inline bool hash_matches(void* data, const Input& input)
{
    std::array<char, 64> digest{};
    return data && detail::sha256_hex(static_cast<unsigned char*>(data), input.size, digest) &&
        std::string_view(digest.data(), digest.size()) == input.sha256;
}

inline bool no_split(const std::wstring& level, LPCSTR name)
{
    if (FS.exist("$level$", name))
        return false;
    const std::string_view file(name);
    const auto path = level + L"\\" + std::wstring(file.begin(), file.end());
    return GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND;
}

struct Chunk
{
    const unsigned char* data = nullptr;
    size_t size = 0;

    u32 word() const
    {
        u32 value;
        std::memcpy(&value, data, sizeof(value));
        return value;
    }

    bool contains_indexed_visuals_through(u32 last) const
    {
        Chunk remaining = *this;
        for (u32 expected = 0; expected <= last; ++expected)
        {
            if (remaining.size < 2 * sizeof(u32) || remaining.word() != expected)
                return false;
            remaining.data += sizeof(u32);
            const u32 bytes = remaining.word();
            remaining.data += sizeof(u32);
            remaining.size -= 2 * sizeof(u32);
            if (!bytes || bytes > remaining.size)
                return false;
            remaining.data += bytes;
            remaining.size -= bytes;
        }
        return true;
    }

    Chunk find(u32 id) const
    {
        Chunk remaining = *this;
        while (remaining.size >= 2 * sizeof(u32))
        {
            const u32 kind = remaining.word();
            remaining.data += sizeof(u32);
            const u32 bytes = remaining.word();
            remaining.data += sizeof(u32);
            remaining.size -= 2 * sizeof(u32);
            // The engine ignores the high bit when looking for a chunk. Refuse
            // a compressed match instead of skipping to a later raw match.
            if (bytes > remaining.size)
                return {};
            if ((kind & 0x7fffffff) == id)
                return kind == id ? Chunk{remaining.data, bytes} : Chunk{};
            remaining.data += bytes;
            remaining.size -= bytes;
        }
        return {};
    }
};

// Inspect the very same authenticated stream using raw bounded views. Neither
// the caller's read position nor IReader's internal chunk cursor changes.
inline bool has_sector_zero(IReader& reader)
{
    if (reader.tell64() != 0 || reader.length64() != cohort[level_stream].size || !reader.pointer())
        return false;
    const Chunk level{static_cast<const unsigned char*>(reader.pointer()), cohort[level_stream].size};
    const Chunk header = level.find(fsL_HEADER);
    hdrLEVEL stored{};
    if (header.size != sizeof(stored))
        return false;
    std::memcpy(&stored, header.data, sizeof(stored));
    if (stored.XRLC_version != XRCL_PRODUCTION_VERSION)
        return false;
    const Chunk portals = level.find(fsL_PORTALS);
    const Chunk sectors = level.find(fsL_SECTORS);
    const Chunk sector = sectors.find(0);
    const Chunk sector_portals = sector.find(fsP_Portals);
    const Chunk root = sector.find(fsP_Root);
    // Exact approved St. Clairsville has one sector and no portals.
    constexpr u32 approved_root = 0x000df266;
    return portals.data && portals.size == 0 && sectors.size == 28 && sector.size == 20 &&
        sector_portals.data && sector_portals.size == 0 && root.size == sizeof(u32) &&
        root.word() == approved_root && level.find(fsL_VISUALS).contains_indexed_visuals_through(approved_root);
}

// Attestation of the actual input consumed by the normal GMLib parser.
bool mounted_material_library_matches();

struct LoadPins
{
    OwnerPins owner;
    const CDB::MODEL* model = nullptr;
    const Fvector* vertices = nullptr;
    const CDB::TRI* triangles = nullptr;

    bool same_storage(CObjectSpace& space) const
    {
        return model == space.GetStaticModel() && vertices == space.GetStaticModel()->get_verts() &&
            triangles == space.GetStaticModel()->get_tris();
    }
    detail::ReadPin renderer_receipt;
    detail::ReadPin mounted_bin;
    detail::ReadPin mounted_executable;
    detail::ReadPin mounted_intent;
    detail::ReadPin mounted_overlay;
    detail::ReadPin mounted_material;
    std::array<unsigned char, detail::mounted_overlay_size> overlay_bytes{};

    bool authorize_mounted_owner() try
    {
        const std::wstring bin = owner.root + L"\\bin";
        const std::wstring expected = bin + L"\\" + detail::mounted_image;
        wchar_t image[MAX_PATH]{};
        const DWORD length = GetModuleFileNameW(nullptr, image, MAX_PATH);
        if (!length || length >= MAX_PATH || !detail::equal_path(std::wstring_view(image, length), expected) ||
            !mounted_bin.open(bin, true) || !mounted_executable.open(expected, false))
            return false;

        const HANDLE executable = mounted_executable.get();
        LARGE_INTEGER size{};
        if (!GetFileSizeEx(executable, &size) || size.QuadPart <= 0 || size.QuadPart > MAXDWORD)
            return false;
        Mapping mapping;
        mapping.handle = CreateFileMappingW(executable, nullptr, PAGE_READONLY, 0, 0, nullptr);
        const View view(&mapping);
        std::array<char, 64> image_sha{};
        return view.data && detail::sha256_hex(static_cast<unsigned char*>(view.data),
            static_cast<ULONG>(size.QuadPart), image_sha) && detail::finalized_intent_matches(owner.root,
            owner.nonce, mounted_intent, std::string_view(image_sha.data(), image_sha.size()));
    }
    catch (...)
    {
        return false;
    }

    bool pin_mounted_assets() try
    {
        const std::wstring material_path = owner.root + L"\\gamedata\\gamemtl.xr";
        const std::string narrow(material_path.begin(), material_path.end());
        if (!mounted_material_library_matches() ||
            !FS.matches_indexed_loose_file("$game_data$", "gamemtl.xr", narrow.c_str(),
                detail::mounted_material_size) || !mounted_material.open(material_path, false))
            return false;

        const HANDLE material = mounted_material.get();
        LARGE_INTEGER size{};
        if (!GetFileSizeEx(material, &size) || size.QuadPart != detail::mounted_material_size)
            return false;
        Mapping mapping;
        mapping.handle = CreateFileMappingW(material, nullptr, PAGE_READONLY, 0, 0, nullptr);
        const View view(&mapping);
        constexpr Input material_input{"gamemtl.xr", detail::mounted_material_size, detail::mounted_material_sha};
        return hash_matches(view.data, material_input) &&
            mounted_overlay.open(owner.app + L"\\" + detail::mounted_overlay, false) &&
            mounted_overlay.read_exact(overlay_bytes);
    }
    catch (...)
    {
        return false;
    }

    std::array<detail::ReadPin, input_count> files;
    std::array<std::wstring, input_count> paths;
    std::array<Mapping, input_count> mappings;

    // Last data member: the pending model is destroyed before any input pin.
    std::optional<CDB::MODEL> pending_private_probe;

    bool pin(InputIndex index)
    {
        const auto& input = cohort[index];
        const std::string_view name(input.name);
        auto& path = paths[index];
        path = owner.level + L"\\" + std::wstring(name.begin(), name.end());
        const std::string narrow(path.begin(), path.end());
        const auto reject = [&](LPCSTR stage, DWORD error = 0, LONGLONG actual_size = -1)
        {
            Msg("[WM14-ASSET-PIN] stage=%s input=%s win32=%lu expected_size=%u actual_size=%lld",
                stage, input.name, error, input.size, actual_size);
            return false;
        };
        if (!FS.matches_indexed_loose_file("$level$", input.name, narrow.c_str(), input.size))
            return reject("index");
        if (!files[index].open(path, false))
        {
            if (files[index].get() == INVALID_HANDLE_VALUE)
                return reject("file_open", GetLastError());
            return reject("file_metadata");
        }

        LARGE_INTEGER size{};
        const HANDLE handle = files[index].get();
        if (!GetFileSizeEx(handle, &size))
            return reject("file_size_query", GetLastError());
        if (size.QuadPart != input.size)
            return reject("file_size", 0, size.QuadPart);
        mappings[index].handle = CreateFileMappingW(handle, nullptr, PAGE_READONLY, 0, 0, nullptr);
        if (!mappings[index].handle)
            return reject("file_mapping", GetLastError());
        return true;
    }
};
}
