#pragma once

// Include after the xrEngine precompiled header. This owner-envelope check
// cannot authorize a CDB preview or attest the later R4 outcome.
#include "x_ray.h"
#include "../xrCore/engine_name.h"
#include <array>
#include <string>
#include <string_view>
#include <bcrypt.h>
#include <shellapi.h>

#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "shell32.lib")

namespace rsg_wm14_preview
{
enum class OwnerEnvelope
{
    flag_off,
    rejected,
    matched,
    mounted
};

namespace detail
{
inline constexpr std::wstring_view flag = L"-rsg_wm14_wall_intact_preview";
inline constexpr std::wstring_view mounted_flag = L"-rsg_wm14_mounted_crossing_preflight";
inline constexpr wchar_t mounted_image[] = L"RSG-2.0.52-WM14-MountedPreflight.exe";
inline constexpr wchar_t mounted_overlay[] = L"crossing-overlay.bin";
inline constexpr size_t mounted_overlay_size = 380;
inline constexpr ULONG mounted_material_size = 367053;
inline constexpr std::string_view mounted_material_sha =
    "58B2CE68773EEC1B71EE4F030D57D7F25243034036BEEE0B31FFF5C3E23DEACD";
inline constexpr std::wstring_view token_prefix = L"-wmk_owned_qa_";
inline constexpr std::wstring_view stage_parent =
    L"X:\\Waymark Outlands Supermap\\engine-work\\qa-owned-ohio-loners-rsg252";
inline constexpr std::string_view profile_sha =
    "38B16E54F65A4CC29AA9CD292999E69B2AF547431687C0CBC54FE3977F020FC2";
inline constexpr std::string_view manifest_sha =
    "36258FF28D8A20181027FD88F82223C69E5655B10D7B5C65445060EABB7752D0";
inline constexpr std::string_view marker_magic = "WAYMARK_WM14_WEST_CDB_WALL_INTACT_1";

inline constexpr bool valid_nonce(std::wstring_view nonce) noexcept
{
    if (nonce.size() != 32)
        return false;
    for (wchar_t ch : nonce)
        if (!(ch >= L'0' && ch <= L'9') && !(ch >= L'a' && ch <= L'f'))
            return false;
    return true;
}

inline bool equal_path(std::wstring_view left, std::wstring_view right)
{
    if (left.size() != right.size())
        return false;
    std::wstring path(left);
    for (wchar_t& ch : path)
        if (ch == L'/')
            ch = L'\\';
    return CompareStringOrdinal(path.data(), static_cast<int>(path.size()),
        right.data(), static_cast<int>(right.size()), TRUE) == CSTR_EQUAL;
}

inline bool alias_matches(LPCSTR alias, const std::wstring& expected)
{
    if (!FS.path_exist(alias))
        return false;
    string_path path;
    FS.update_path(path, alias, "");
    const std::string_view bytes(path);
    return equal_path(std::wstring(bytes.begin(), bytes.end()), expected + L"\\");
}

struct Arguments
{
    int count = 0;
    LPWSTR* values = CommandLineToArgvW(GetCommandLineW(), &count);

    Arguments() = default;
    Arguments(const Arguments&) = delete;
    Arguments& operator=(const Arguments&) = delete;
    ~Arguments() { if (values) LocalFree(values); }
};

inline int opt_in_count(const Arguments& argv, std::wstring_view option = flag) noexcept
{
    if (!argv.values)
        return 0;
    int opt_ins = 0;
    for (int i = 1; i < argv.count; ++i)
        if (std::wstring_view(argv.values[i]) == option)
            ++opt_ins;
    return opt_ins;
}

class ReadPin
{
    HANDLE handle = INVALID_HANDLE_VALUE;

public:
    ReadPin() = default;
    ReadPin(const ReadPin&) = delete;
    ReadPin& operator=(const ReadPin&) = delete;
    ~ReadPin() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }

    bool open(const std::wstring& path, bool directory)
    {
        if (handle != INVALID_HANDLE_VALUE)
            return false;
        handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
            OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (handle == INVALID_HANDLE_VALUE || GetFileType(handle) != FILE_TYPE_DISK)
            return false;

        FILE_ATTRIBUTE_TAG_INFO info{};
        if (!GetFileInformationByHandleEx(handle, FileAttributeTagInfo, &info, sizeof(info)) ||
            (info.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
            bool(info.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != directory)
            return false;

        if (!directory)
        {
            BY_HANDLE_FILE_INFORMATION file{};
            if (!GetFileInformationByHandle(handle, &file) || file.nNumberOfLinks != 1)
                return false;
        }

        wchar_t final_path[MAX_PATH]{};
        const DWORD size = GetFinalPathNameByHandleW(handle, final_path, MAX_PATH,
            FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (!size || size >= MAX_PATH)
            return false;
        return equal_path(std::wstring_view(final_path, size), L"\\\\?\\" + path);
    }

    HANDLE get() const noexcept { return handle; }

    template <size_t Capacity>
    bool read_bounded(std::array<unsigned char, Capacity>& data, DWORD& read) const
    {
        LARGE_INTEGER size{};
        return GetFileSizeEx(handle, &size) && size.QuadPart > 0 &&
            size.QuadPart <= static_cast<LONGLONG>(Capacity) &&
            ReadFile(handle, data.data(), static_cast<DWORD>(size.QuadPart), &read, nullptr) &&
            read == size.QuadPart;
    }

    template <size_t Size>
    bool read_exact(std::array<unsigned char, Size>& data) const
    {
        LARGE_INTEGER size{};
        DWORD read = 0;
        return GetFileSizeEx(handle, &size) && size.QuadPart == static_cast<LONGLONG>(Size) &&
            ReadFile(handle, data.data(), static_cast<DWORD>(Size), &read, nullptr) && read == Size;
    }
};

inline bool sha256_hex(unsigned char* bytes, ULONG size, std::array<char, 64>& output)
{
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        return false;
    std::array<unsigned char, 32> digest{};
    const auto result = BCryptHash(algorithm, nullptr, 0, bytes, size,
        digest.data(), static_cast<ULONG>(digest.size()));
    if (BCryptCloseAlgorithmProvider(algorithm, 0) < 0 || result < 0)
        return false;

    constexpr char hex[] = "0123456789ABCDEF";
    for (size_t i = 0; i < digest.size(); ++i)
    {
        output[2 * i] = hex[digest[i] >> 4];
        output[2 * i + 1] = hex[digest[i] & 15];
    }
    return true;
}

inline bool profile_matches(const std::wstring& root, ReadPin& pin)
{
    std::array<unsigned char, 2610> bytes{};
    std::array<char, 64> digest{};
    return pin.open(root + L"\\fsgame-portable.ltx", false) && pin.read_exact(bytes) &&
        sha256_hex(bytes.data(), static_cast<ULONG>(bytes.size()), digest) &&
        std::string_view(digest.data(), digest.size()) == profile_sha;
}

inline bool marker_matches(const std::wstring& app, std::wstring_view nonce, ReadPin& pin)
{
    std::array<unsigned char, marker_magic.size() + 32 + manifest_sha.size() + profile_sha.size() + 4> bytes{};
    if (!pin.open(app + L"\\ohio-west-cdb-wall-intact.ownership", false) || !pin.read_exact(bytes))
        return false;

    const std::string expected = std::string(marker_magic) + '\n' +
        std::string(nonce.begin(), nonce.end()) + '\n' + std::string(manifest_sha) + '\n' +
        std::string(profile_sha) + '\n';
    return std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()) == expected;
}

inline bool finalized_intent_matches(const std::wstring& root, std::wstring_view nonce,
    ReadPin& intent, std::string_view mounted_image_sha = {})
{
    std::array<unsigned char, 8192> bytes{};
    DWORD read = 0;
    std::array<char, 64> digest{};
    if (!intent.open(root + L"\\intent.json", false) || !intent.read_bounded(bytes, read) ||
        !sha256_hex(bytes.data(), read, digest))
        return false;

    const wchar_t* prefix = mounted_image_sha.empty() ? L"Local\\WaymarkWM14FinalizedIntent1-" :
        L"Local\\WaymarkWM14MountedFinalizedIntent1-";
    std::wstring name = prefix + std::wstring(nonce) + L"-" + std::to_wstring(GetCurrentProcessId()) +
        L"-" + std::wstring(digest.begin(), digest.end());
    if (!mounted_image_sha.empty())
        name += L"-" + std::wstring(mounted_image_sha.begin(), mounted_image_sha.end());
    const HANDLE event = OpenEventW(SYNCHRONIZE, FALSE, name.c_str());
    if (!event)
        return false;
    const DWORD result = WaitForSingleObject(event, 0);
    CloseHandle(event);
    return result == WAIT_OBJECT_0;
}
}

struct OwnerPins
{
    std::wstring app;
    std::wstring level;
    std::wstring root;
    std::wstring nonce;
    std::array<detail::ReadPin, 9> directories;
    detail::ReadPin profile;
    detail::ReadPin receipt;
};

// Called on the level writer after CApplication::Level_Set.
inline OwnerEnvelope check_owner_envelope(u32 selected, OwnerPins& pins) noexcept try
{
    using namespace detail;
    Arguments argv;
    if (!argv.values)
        return OwnerEnvelope::rejected;
    const int opt_ins = opt_in_count(argv);
    const int mounted = opt_in_count(argv, mounted_flag);
    if (!opt_ins && !mounted)
        return OwnerEnvelope::flag_off;

    if (std::string_view(XRAY_MT_VERSION) != "2.0.52" || opt_ins != 1 || mounted > 1 ||
        argv.count != 6 + mounted || std::wstring_view(argv.values[1]) != L"-fsltx" ||
        std::wstring_view(argv.values[2]) != L"fsgame-portable.ltx" ||
        std::wstring_view(argv.values[5]) != flag ||
        (mounted && std::wstring_view(argv.values[6]) != mounted_flag))
        return OwnerEnvelope::rejected;

    const std::wstring_view token(argv.values[3]);
    if (token.substr(0, token_prefix.size()) != token_prefix ||
        !valid_nonce(token.substr(token_prefix.size())))
        return OwnerEnvelope::rejected;
    const std::wstring_view nonce = token.substr(token_prefix.size());
    const std::wstring_view mode(argv.values[4]);
    const bool sync = Core.ParamsData.test(ECoreParams::rsg_portable_r4_lod);
    const bool async = Core.ParamsData.test(ECoreParams::rsg_portable_r4_lod_async);
    if (sync == async || (sync && mode != L"-rsg_portable_r4_lod") ||
        (async && mode != L"-rsg_portable_r4_lod_async"))
        return OwnerEnvelope::rejected;

    if (!pApp || selected >= pApp->Levels.size() || selected != pApp->Level_Current ||
        !pApp->Levels[selected].folder ||
        std::string_view(pApp->Levels[selected].folder) != "wm14_st_clairsville\\")
        return OwnerEnvelope::rejected;

    const std::wstring root = std::wstring(stage_parent) + L"\\run-" + std::wstring(nonce);
    const std::wstring app = root + L"\\appdata-ohio-lod";
    const std::wstring game = root + L"\\gamedata";
    const std::wstring levels = game + L"\\levels";
    const std::wstring level = levels + L"\\wm14_st_clairsville";
    wchar_t cwd[MAX_PATH]{};
    const DWORD cwd_size = GetCurrentDirectoryW(MAX_PATH, cwd);
    if (!cwd_size || cwd_size >= MAX_PATH || !equal_path(std::wstring_view(cwd, cwd_size), root) ||
        GetDriveTypeW(L"X:\\") != DRIVE_FIXED ||
        !alias_matches("$fs_root$", root) || !alias_matches("$app_data_root$", app) ||
        !alias_matches("$game_data$", game) || !alias_matches("$game_levels$", levels) ||
        !alias_matches("$level$", level))
        return OwnerEnvelope::rejected;

    const std::array<std::wstring, 9> directories{{L"X:\\", L"X:\\Waymark Outlands Supermap",
        L"X:\\Waymark Outlands Supermap\\engine-work", std::wstring(stage_parent),
        root, app, game, levels, level}};
    for (size_t i = 0; i < directories.size(); ++i)
        if (!pins.directories[i].open(directories[i], true))
            return OwnerEnvelope::rejected;
    if (!profile_matches(root, pins.profile) || !marker_matches(app, nonce, pins.receipt))
        return OwnerEnvelope::rejected;
    if (mounted)
    {
        pins.root = root;
        pins.nonce = nonce;
    }
    else
    {
        ReadPin intent;
        if (!finalized_intent_matches(root, nonce, intent))
            return OwnerEnvelope::rejected;
    }

    pins.app = app;
    pins.level = level;
    return mounted ? OwnerEnvelope::mounted : OwnerEnvelope::matched;
}
catch (...)
{
    return OwnerEnvelope::rejected;
}
}
