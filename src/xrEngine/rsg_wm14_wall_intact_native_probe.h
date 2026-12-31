#pragma once

#include "../xrCDB/rsg_wm14_wall_intact_geometry.h"
#include <array>
#include <cstdio>
#include <cwchar>
#include <filesystem>
#include <psapi.h>

namespace rsg::wm14_wall_intact::diagnostic
{
inline constexpr wchar_t flag[] = L"-rsg_wm14_wall_intact_collision_check";
inline constexpr wchar_t crossing_flag[] = L"-rsg_wm14_open_crossing_collision_check";
inline constexpr wchar_t result_dir[] =
    L"X:\\Waymark Outlands Supermap\\engine-work\\west-cdb-wall-intact-native-probe-source";
inline constexpr wchar_t crossing_result_dir[] =
    L"X:\\Waymark Outlands Supermap\\engine-work\\rsg238-wm14-open-crossing-native-probe-source";
inline constexpr s64 wmt_size = 14112;
inline constexpr std::array<unsigned char, 32> wmt_sha256{{
    0x45, 0x5a, 0xeb, 0x35, 0x94, 0x2c, 0x36, 0x24,
    0xef, 0xf9, 0x90, 0xff, 0x4f, 0xf2, 0xd7, 0xe2,
    0xfa, 0x14, 0xe3, 0x13, 0xd4, 0x13, 0xa9, 0x8b,
    0x87, 0x88, 0xb6, 0xa2, 0x7a, 0xc4, 0xc1, 0x4e
}};

class Handle
{
    HANDLE value_ = INVALID_HANDLE_VALUE;

public:
    Handle() = default;
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { if (*this) CloseHandle(value_); }

    HANDLE get() const { return value_; }
    explicit operator bool() const { return value_ && value_ != INVALID_HANDLE_VALUE; }

    // All owners in this driver assign each handle once.
    void attach(HANDLE value) { value_ = value; }
};

class Mapping
{
    Handle section_;
    void* bytes_ = nullptr;

public:
    Mapping() = default;
    Mapping(const Mapping&) = delete;
    Mapping& operator=(const Mapping&) = delete;
    ~Mapping() { if (bytes_) UnmapViewOfFile(bytes_); }

    void* bytes() const { return bytes_; }
    bool open(HANDLE file)
    {
        section_.attach(CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr));
        if (section_)
            bytes_ = MapViewOfFile(section_.get(), FILE_MAP_READ, 0, 0, 0);
        return bytes_ != nullptr;
    }
};

inline bool OpenPinned(const std::filesystem::path& path, bool directory, Handle& output)
{
    const DWORD flags = FILE_FLAG_OPEN_REPARSE_POINT | (directory ? FILE_FLAG_BACKUP_SEMANTICS : 0);
    const DWORD access = directory ? FILE_READ_ATTRIBUTES : GENERIC_READ;
    // Existing streams can continue to read the same path. Both kinds exclude
    // delete/rename, and the file pin additionally excludes sharing for writes.
    const DWORD share = directory ? FILE_SHARE_READ | FILE_SHARE_WRITE : FILE_SHARE_READ;
    output.attach(CreateFileW(path.c_str(), access, share, nullptr, OPEN_EXISTING, flags, nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    if (!output || !GetFileInformationByHandle(output.get(), &info) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
        ((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) != directory ||
        (!directory && info.nNumberOfLinks != 1))
        return false;

    std::array<wchar_t, MAX_PATH + 4> actual{};
    const DWORD length = GetFinalPathNameByHandleW(output.get(), actual.data(), static_cast<DWORD>(actual.size()),
        FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    const std::wstring expected = L"\\\\?\\" + path.native();
    return length && length < actual.size() &&
        CompareStringOrdinal(actual.data(), -1, expected.c_str(), -1, TRUE) == CSTR_EQUAL;
}

inline bool MapAndCheck(HANDLE file, ULONG size, const std::array<unsigned char, 32>& expected, Mapping& view)
{
    LARGE_INTEGER length{};
    if (!GetFileSizeEx(file, &length) || length.QuadPart != size || !view.open(file))
        return false;

    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        return false;
    std::array<unsigned char, 32> digest{};
    const auto status = BCryptHash(algorithm, nullptr, 0, static_cast<PUCHAR>(view.bytes()),
        size, digest.data(), static_cast<ULONG>(digest.size()));
    return BCryptCloseAlgorithmProvider(algorithm, 0) >= 0 && status >= 0 && digest == expected;
}

inline bool WriteLine(HANDLE log, const char* line)
{
    const auto size = static_cast<DWORD>(std::strlen(line));
    DWORD written = 0;
    return WriteFile(log, line, size, &written, nullptr) && written == size && FlushFileBuffers(log);
}

inline int Reject(HANDLE log, const char* reason, u32 record = u32(-1))
{
    char line[160];
    std::snprintf(line, sizeof(line), "reject reason=%s record=%u\n", reason, static_cast<unsigned>(record));
    return WriteLine(log, line) ? 2 : 3;
}

inline const char* Reason(Error error)
{
    switch (error)
    {
    case Error::cform_identity: return "cform_identity";
    case Error::cform_layout: return "cform_layout";
    case Error::cform_vertices: return "cform_vertices";
    case Error::cform_indices: return "cform_indices";
    case Error::wmt_or_stock_seam: return "wmt_or_stock_seam";
    case Error::preview_arrays: return "preview_arrays";
    case Error::material_preflight: return "raw_attribute";
    case Error::checked_tree: return "checked_tree";
    case Error::west_ray: return "west_ray";
    case Error::east_ray: return "east_ray";
    case Error::seam_ray: return "seam_ray";
    case Error::seam_box: return "seam_box";
    case Error::retained_wall: return "retained_wall";
    case Error::crossing_overlay: return "crossing_overlay";
    case Error::crossing_blocked: return "crossing_blocked";
    case Error::crossing_ray: return "crossing_ray";
    default: return "unexpected_stage_state";
    }
}

inline int CheckGeometry(const IReader& reader, const std::filesystem::path& wmt, HANDLE log,
    const CrossingInput* crossing)
{
    u32 bad_face = u32(-1);
    const auto inspect_raw = [&](const CDB::TRI* faces, u32 count)
    {
        if (count != detail::final_faces + (crossing ? detail::crossing_faces : 0))
            return false;
        for (const u32 first : {1072u, 25754386u})
            for (u32 face = first; face < first + 16; ++face)
                if (faces[face].dummy != 0)
                {
                    bad_face = face;
                    return false;
                }
        for (const u32 face : {24946416u, 24946417u, 24946864u, 24946865u})
            if (faces[face].dummy != detail::crossing_attribute)
            {
                bad_face = face;
                return false;
            }
        for (u32 face = 0; face < count; ++face)
        {
            const u32 expected_tail = face < detail::final_faces ? 0 : detail::crossing_attribute;
            if (faces[face].sector || (face >= tail::stock_face_count && faces[face].dummy != expected_tail))
            {
                bad_face = face;
                return false;
            }
        }
        return true;
    };

    std::optional<CDB::MODEL> model;
    Fbox bounds{};
    const auto result = detail::PrepareGeometry(reader, wmt, model, bounds, inspect_raw, crossing);
    model.reset();
    if (result.error != Error::none)
        return Reject(log, Reason(result.error), result.error == Error::material_preflight ? bad_face : result.record);
    return 0;
}

inline int Run(const std::wstring& run, const std::wstring& test, bool crossing)
{
    constexpr std::size_t nonce_size = 32;
    if (run.size() != 4 + nonce_size || run.compare(0, 4, L"run-") ||
        run.find_first_not_of(L"0123456789abcdef", 4) != std::wstring::npos ||
        (!test.empty() && test != L"reader-offset"))
        return 2;

    const std::filesystem::path stage = std::filesystem::path(crossing ? crossing_result_dir : result_dir) / run;
    std::array<Handle, 5> directories;
    auto ancestor = stage.root_path();
    if (!OpenPinned(ancestor, true, directories[0]))
        return 2;
    std::size_t index = 1;
    for (const auto& segment : stage.relative_path())
    {
        ancestor /= segment;
        if (index == directories.size() || !OpenPinned(ancestor, true, directories[index++]))
            return 2;
    }

    Handle log;
    log.attach(CreateFileW((stage / "native-proof.log").c_str(), GENERIC_WRITE, FILE_SHARE_READ,
        nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!log)
        return 2;
    if (!WriteLine(log.get(), crossing
        ? "begin scope=open_crossing_raw_geometry mounted_gmlib=0 renderer=0 publication=0\n"
        : "begin scope=raw_geometry mounted_gmlib=0 renderer=0 publication=0\n"))
        return 3;

    Handle cform;
    if (!OpenPinned(stage / "level.cform", false, cform))
        return Reject(log.get(), "cform_pin");
    LARGE_INTEGER cform_size{};
    if (!GetFileSizeEx(cform.get(), &cform_size) || cform_size.QuadPart != tail::stock_byte_count)
        return Reject(log.get(), "cform_size");

    Handle wmt;
    const auto wmt_path = stage / "level.wmt";
    if (!OpenPinned(wmt_path, false, wmt))
        return Reject(log.get(), "wmt_pin");
    Mapping wmt_view;
    if (!MapAndCheck(wmt.get(), static_cast<ULONG>(wmt_size), wmt_sha256, wmt_view))
        return Reject(log.get(), "wmt_identity");

    Handle overlay;
    Mapping overlay_view;
    if (crossing)
    {
        if (!OpenPinned(stage / "crossing-overlay.bin", false, overlay))
            return Reject(log.get(), "overlay_pin");
        if (!MapAndCheck(overlay.get(), static_cast<ULONG>(detail::crossing_size), detail::crossing_sha256, overlay_view))
            return Reject(log.get(), "overlay_identity");
    }
    const CrossingInput crossing_input{static_cast<const unsigned char*>(overlay_view.bytes()),
        crossing ? detail::crossing_size : 0};

    Mapping cform_view;
    if (!cform_view.open(cform.get()))
        return Reject(log.get(), "cform_mapping");

    // Same early diagnostic Core/Debug lifecycle as the existing portable
    // collision check, with the game locator and app startup disabled.
    Debug._initialize(true);
    Debug.set_crashhandler([]() { TerminateProcess(GetCurrentProcess(), 3); });
    Core._initialize(crossing ? "rsg_wm14_open_crossing_collision_check"
        : "rsg_wm14_wall_intact_collision_check", nullptr, FALSE);
    int status;
    {
        IReader reader(cform_view.bytes(), cform_size.QuadPart);
        if (test == L"reader-offset")
            reader.seek64(1);
        status = CheckGeometry(reader, wmt_path, log.get(), crossing ? &crossing_input : nullptr);
    }
    Core._destroy();
    if (status)
        return status;

    PROCESS_MEMORY_COUNTERS_EX memory{};
    memory.cb = sizeof(memory);
    if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), memory.cb))
        return Reject(log.get(), "peak_memory_unavailable");
    char summary[512];
    if (crossing)
    {
        std::snprintf(summary, sizeof(summary),
            "pass open_crossing_raw_geometry vertices=%u faces=%u east_floor=1074 west_floor=31329071 "
            "gap_east_west=clear gap_west_east=clear south_wall=24946865 north_wall=31329226 "
            "west_guard=31329229 south_guard=31329231 north_guard=31329233 "
            "peak_working_set_bytes=%llu peak_pagefile_usage_bytes=%llu model_destroyed=1\n",
            detail::final_vertices + detail::crossing_vertices, detail::final_faces + detail::crossing_faces,
            static_cast<unsigned long long>(memory.PeakWorkingSetSize),
            static_cast<unsigned long long>(memory.PeakPagefileUsage));
        return WriteLine(log.get(), summary) ? 0 : 3;
    }
    std::snprintf(summary, sizeof(summary),
        "pass raw_geometry stock_vertices=%u stock_faces=%u tail_vertices=%u tail_faces=%u "
        "vertices=%u faces=%u west_ray=pass east_ray=pass seam_ray=pass seam_box=pass retained_wall=pass "
        "peak_working_set_bytes=%llu peak_pagefile_usage_bytes=%llu model_destroyed=1\n",
        tail::stock_vertex_count, tail::stock_face_count, static_cast<unsigned>(tail::tail_vertex_count),
        static_cast<unsigned>(tail::tail_face_count), detail::final_vertices, detail::final_faces,
        static_cast<unsigned long long>(memory.PeakWorkingSetSize),
        static_cast<unsigned long long>(memory.PeakPagefileUsage));
    return WriteLine(log.get(), summary) ? 0 : 3;
}
}
