#pragma once

#include "Fmesh.h"
#include "rsg_wm14_preview_owner_envelope.h"
#include <cstdio>
#include <cstring>

namespace rsg::loners_bench_geometry
{
using rsg_wm14_preview::detail::Arguments;
using rsg_wm14_preview::detail::ReadPin;
using rsg_wm14_preview::detail::equal_path;
using rsg_wm14_preview::detail::opt_in_count;
using rsg_wm14_preview::detail::sha256_hex;
using rsg_wm14_preview::detail::valid_nonce;

inline constexpr std::wstring_view flag = L"-rsg_loners_bench_geometry_check";
inline constexpr wchar_t run_directory[] =
    L"Y:\\Waymark Outlands Build Work\\rsg247-loners-bench-native-probe-source\\qa-run";
inline constexpr wchar_t fixture_directory[] =
    L"Y:\\Waymark Outlands Build Work\\loners-r4-bench-smoke-fixture";
inline constexpr wchar_t image_name[] = L"RSG-2.0.47-LonersBenchGeometryCheck.exe";
inline constexpr char manifest_sha[] =
    "737AD81F5CB3F8764F13163E06AEB521262067BC741C14376623BAA5C45FC5FC";
inline constexpr char mesh_sha[] =
    "065721C663318404CDBEF5941991BECCB7734AA58FB91D856099389FF6EC102B";

struct Child
{
    const wchar_t* dds;
    std::string_view texture;
    std::string_view sha;
    u32 count;
};

inline constexpr Child expected_children[] = {
    {L"loners_dry_oak.dds", "wmk\\outlands\\yard\\loners_dry_oak",
        "432057FD12340FBF5C3E1F7FFF0C0176AB1CF1DC39B19E0F83604001149E3A54", 72},
    {L"loners_iron_dark.dds", "wmk\\outlands\\yard\\loners_iron_dark",
        "88311F1AC08B869302EE9D3F4AF044386101305E4BD11E2BCDF193C94B2ABFC9", 216},
    {L"loners_washed_oak.dds", "wmk\\outlands\\yard\\loners_washed_oak",
        "B44C9A96FE53FD94D091BE46EF00AD19A63DFA2FBF9E21504E6F7C471CE4263E", 72}
};

inline bool image_digest(const ReadPin& image, std::array<char, 64>& digest)
{
    constexpr LONGLONG size_limit = 128 * 1024 * 1024;
    LARGE_INTEGER length{};
    if (!GetFileSizeEx(image.get(), &length) || length.QuadPart <= 0 || length.QuadPart > size_limit)
        return false;
    const HANDLE section = CreateFileMappingW(image.get(), nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (!section)
        return false;
    const void* view = MapViewOfFile(section, FILE_MAP_READ, 0, 0, 0);
    CloseHandle(section);
    if (!view)
        return false;
    const bool hashed = sha256_hex(const_cast<unsigned char*>(static_cast<const unsigned char*>(view)),
        static_cast<ULONG>(length.QuadPart), digest);
    UnmapViewOfFile(view);
    return hashed;
}

inline bool owner_signaled(std::wstring_view nonce, const ReadPin& image)
{
    std::array<char, 64> digest{};
    if (!image_digest(image, digest))
        return false;
    const std::wstring event_name = L"Local\\WaymarkLonersBenchGeometry1-" + std::wstring(nonce) +
        L"-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
        std::wstring(manifest_sha, manifest_sha + 64) + L"-" + std::wstring(digest.begin(), digest.end());
    const HANDLE event = OpenEventW(SYNCHRONIZE, FALSE, event_name.c_str());
    if (!event)
        return false;
    const DWORD signaled = WaitForSingleObject(event, 0);
    CloseHandle(event);
    return signaled == WAIT_OBJECT_0;
}

template <size_t Size>
inline bool read_pinned(const std::wstring& path, ReadPin& pin, std::array<unsigned char, Size>& bytes,
    std::string_view expected)
{
    std::array<char, 64> digest{};
    return pin.open(path, false) && pin.read_exact(bytes) &&
        sha256_hex(bytes.data(), static_cast<ULONG>(bytes.size()), digest) &&
        std::string_view(digest.data(), digest.size()) == expected;
}

struct Chunk
{
    void* bytes = nullptr;
    int size = 0;
};

// The pinned fixture uses only standard uncompressed 32-bit OGF chunk headers.
inline bool read_chunk(IReader& reader, u32 id, Chunk& chunk)
{
    if (reader.elapsed() < 8 || reader.r_u32() != id)
        return false;
    const u32 size = reader.r_u32();
    if (!size || size > static_cast<u32>(reader.elapsed()))
        return false;
    chunk = {reader.pointer(), static_cast<int>(size)};
    reader.advance(chunk.size);
    return true;
}

inline bool check_header(IReader& reader, u8 type)
{
    static_assert(sizeof(ogf_header) == 44);
    Chunk chunk;
    if (!read_chunk(reader, OGF_HEADER, chunk) || chunk.size != sizeof(ogf_header))
        return false;
    IReader payload(chunk.bytes, chunk.size);
    return payload.r_u8() == xrOGF_FormatVersion && payload.r_u8() == type && payload.r_u16() == 0;
}

inline bool check_child(const Chunk& child, const Child& expected)
{
    IReader visual(child.bytes, child.size);
    Chunk texture, vertices, indices;
    if (!check_header(visual, MT_NORMAL) || !read_chunk(visual, OGF_TEXTURE, texture) ||
        !read_chunk(visual, OGF_VERTICES, vertices) || !read_chunk(visual, OGF_INDICES, indices) || !visual.eof())
        return false;

    constexpr char shader[] = "models\\model";
    const size_t texture_length = expected.texture.size();
    const auto* name = static_cast<const char*>(texture.bytes);
    if (static_cast<size_t>(texture.size) != texture_length + 1 + sizeof(shader) ||
        std::string_view(name, texture_length) != expected.texture || name[texture_length] != '\0' ||
        std::memcmp(name + texture_length + 1, shader, sizeof(shader)) != 0)
        return false;

    constexpr u32 stride_words = 8; // position XYZ, normal XYZ, and UV
    constexpr u32 fvf = D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_TEX1;
    IReader v(vertices.bytes, vertices.size);
    if (vertices.size != static_cast<int>(8 + expected.count * stride_words * sizeof(u32)) ||
        v.r_u32() != fvf || v.r_u32() != expected.count)
        return false;
    for (u32 i = 0; i < expected.count * stride_words; ++i)
        if ((v.r_u32() & 0x7f800000u) == 0x7f800000u)
            return false;

    IReader idx(indices.bytes, indices.size);
    if (indices.size != static_cast<int>(4 + expected.count * sizeof(u16)) ||
        idx.r_u32() != expected.count || expected.count % 3 != 0)
        return false;
    for (u32 j = 0; j < expected.count; ++j)
        if (idx.r_u16() >= expected.count)
            return false;
    return true;
}

inline bool check_geometry(IReader& root)
{
    Chunk hierarchy, description;
    if (!check_header(root, MT_HIERRARHY) || !read_chunk(root, OGF_CHILDREN, hierarchy) ||
        !read_chunk(root, OGF_S_DESC, description) || !root.eof())
        return false;

    IReader children(hierarchy.bytes, hierarchy.size);
    for (u32 i = 0; i < 3; ++i)
    {
        Chunk child;
        if (!read_chunk(children, i, child) || !check_child(child, expected_children[i]))
            return false;
    }
    return children.eof() != FALSE;
}

inline int report(const char* line, int status)
{
    const DWORD size = static_cast<DWORD>(std::strlen(line));
    DWORD written = 0;
    return WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), line, size, &written, nullptr) && written == size
        ? status : 3;
}

inline int run(const Arguments& args)
{
    if (std::string_view(XRAY_MT_VERSION) != "2.0.47" || args.count != 3 ||
        std::wstring_view(args.values[1]) != flag || !valid_nonce(args.values[2]))
        return report("reject reason=arguments\n", 2);

    const std::wstring run(run_directory);
    const std::wstring image = run + L"\\" + image_name;
    wchar_t cwd[MAX_PATH]{}, module[MAX_PATH]{};
    const DWORD cwd_length = GetCurrentDirectoryW(MAX_PATH, cwd);
    const DWORD module_length = GetModuleFileNameW(nullptr, module, MAX_PATH);
    if (!cwd_length || cwd_length >= MAX_PATH || !module_length || module_length >= MAX_PATH ||
        !equal_path(std::wstring_view(cwd, cwd_length), run) ||
        !equal_path(std::wstring_view(module, module_length), image))
        return report("reject reason=run_path\n", 2);

    constexpr wchar_t parent[] = L"Y:\\Waymark Outlands Build Work";
    const std::wstring owner_paths[] = {L"Y:\\", parent, run.substr(0, run.find_last_of(L'\\')), run};
    std::array<ReadPin, 4> owner_directories;
    for (size_t i = 0; i < owner_directories.size(); ++i)
        if (!owner_directories[i].open(owner_paths[i], true))
            return report("reject reason=run_directory_pin\n", 2);

    ReadPin image_pin;
    if (!image_pin.open(image, false) || !owner_signaled(args.values[2], image_pin))
        return report("reject reason=owner_event_or_image_pin\n", 2);

    const std::wstring fixture(fixture_directory);
    const std::wstring meshes = fixture + L"\\meshes";
    const std::wstring textures = fixture + L"\\textures";
    const std::wstring mesh_dir = meshes + L"\\wmk\\outlands\\smoke";
    const std::wstring texture_dir = textures + L"\\wmk\\outlands\\yard";
    const std::wstring fixture_paths[] = {fixture, meshes, meshes + L"\\wmk",
        meshes + L"\\wmk\\outlands", mesh_dir, textures, textures + L"\\wmk",
        textures + L"\\wmk\\outlands", texture_dir};
    std::array<ReadPin, 9> fixture_directories;
    for (size_t i = 0; i < fixture_directories.size(); ++i)
        if (!fixture_directories[i].open(fixture_paths[i], true))
            return report("reject reason=fixture_directory_pin\n", 2);

    ReadPin manifest_pin, mesh_pin;
    std::array<ReadPin, 3> texture_pins;
    std::array<unsigned char, 1444> manifest{};
    std::array<unsigned char, 12897> mesh{};
    std::array<unsigned char, 192> texture{};
    if (!read_pinned(fixture + L"\\manifest.json", manifest_pin, manifest, manifest_sha))
        return report("reject reason=fixture_manifest_pin\n", 2);
    if (!read_pinned(mesh_dir + L"\\loners_bench_r4_065721c6.ogf", mesh_pin, mesh, mesh_sha))
        return report("reject reason=fixture_mesh_pin\n", 2);
    for (size_t i = 0; i < texture_pins.size(); ++i)
        if (!read_pinned(texture_dir + L"\\" + expected_children[i].dds,
            texture_pins[i], texture, expected_children[i].sha))
            return report("reject reason=fixture_texture_pin\n", 2);

    IReader geometry(mesh.data(), static_cast<s64>(mesh.size()));
    if (!check_geometry(geometry))
        return report("reject reason=fixture_geometry\n", 2);
    return report("pass native_ogf_geometry children=3 vertices=360 triangles=120 dds_pins=3\n", 0);
}

inline bool try_run(int& status) noexcept
{
    const Arguments args;
    if (!opt_in_count(args, flag))
        return false;
    try
    {
        status = run(args);
    }
    catch (...)
    {
        status = report("reject reason=exception\n", 2);
    }
    return true;
}
}
