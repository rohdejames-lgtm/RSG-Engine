#pragma once
#include "GameMtlLib.h"
#include "rsg_loners_bench_geometry_probe.h"

namespace rsg::synthetic_material_smoke
{
using namespace rsg_wm14_preview::detail;
namespace prior = rsg::loners_bench_geometry;
inline constexpr std::wstring_view flag = L"-rsg248_synthetic_material_smoke";
inline constexpr wchar_t run[] = L"Y:\\Waymark Outlands Build Work\\rsg248-synthetic-material-smoke-source\\qa-run";
inline constexpr wchar_t image_name[] = L"RSG-2.0.48-SyntheticMaterialSmoke.exe";
inline constexpr wchar_t fixture[] = L"Y:\\Waymark Outlands Build Work\\wm14-synthetic-material-fixture\\game_data";
inline constexpr char fixture_ansi[] = "Y:\\Waymark Outlands Build Work\\wm14-synthetic-material-fixture\\game_data\\";
inline constexpr char fixture_file[] = "Y:\\Waymark Outlands Build Work\\wm14-synthetic-material-fixture\\game_data\\gamemtl.xr";
inline constexpr char sha[] = "3586DE995DAC75FB19529B8A3D9D4776EF282F693C04A905AA20094C17202F55";
inline int report(const char* s, int status) { return prior::report(s, status); }

inline bool absent(const std::wstring& path)
{
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return false;
    return GetLastError() == ERROR_FILE_NOT_FOUND;
}
inline bool inventory()
{
    WIN32_FIND_DATAW data{};
    HANDLE h = FindFirstFileW((std::wstring(fixture) + L"\\*").c_str(), &data);
    if (h == INVALID_HANDLE_VALUE) return false;
    unsigned count = 0; bool ok = true;
    do {
        if (!wcscmp(data.cFileName, L".") || !wcscmp(data.cFileName, L"..")) continue;
        ++count;
        if (wcscmp(data.cFileName, L"gamemtl.xr") || (data.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) ok = false;
    } while (FindNextFileW(h, &data));
    const DWORD error = GetLastError(); FindClose(h);
    return ok && count == 1 && error == ERROR_NO_MORE_FILES;
}
inline bool approved(std::wstring_view nonce, const ReadPin& image)
{
    std::array<char,64> digest{};
    if (!prior::image_digest(image, digest)) return false;
    const std::wstring name = L"Local\\WaymarkSyntheticMaterial1-" + std::wstring(nonce) + L"-" +
        std::to_wstring(GetCurrentProcessId()) + L"-" + std::wstring(sha, sha + 64) + L"-" +
        std::wstring(digest.begin(), digest.end());
    HANDLE event = OpenEventW(SYNCHRONIZE, FALSE, name.c_str());
    if (!event) return false;
    const bool signaled = WaitForSingleObject(event, 0) == WAIT_OBJECT_0;
    CloseHandle(event); return signaled;
}
inline int run_check(const Arguments& args)
{
    if (std::string_view(XRAY_MT_VERSION) != "2.0.48" || args.count != 4 ||
        std::wstring_view(args.values[1]) != flag || !valid_nonce(args.values[2]) ||
        std::wstring_view(args.values[3]) != L"-nolog") return report("reject reason=arguments\n", 2);
    const std::wstring exe = std::wstring(run) + L"\\" + image_name;
    wchar_t cwd[MAX_PATH]{}, module[MAX_PATH]{}, core[MAX_PATH]{};
    const DWORD c = GetCurrentDirectoryW(MAX_PATH, cwd), m = GetModuleFileNameW(nullptr, module, MAX_PATH);
    const DWORD k = GetModuleFileNameW(GetModuleHandleA(MODULE_NAME), core, MAX_PATH);
    if (!c || c >= MAX_PATH || !m || m >= MAX_PATH || !k || k >= MAX_PATH ||
        !equal_path(std::wstring_view(cwd,c),run) || !equal_path(std::wstring_view(module,m),exe))
        return report("reject reason=run_path\n",2);
    const std::wstring core_path(core,k);
    const auto slash = core_path.find_last_of(L"\\/");
    if (slash == std::wstring::npos || !equal_path(core_path.substr(0,slash),run))
        return report("reject reason=core_module_path\n",2);
    const std::wstring dirs[] = {L"Y:\\", L"Y:\\Waymark Outlands Build Work",
        L"Y:\\Waymark Outlands Build Work\\rsg248-synthetic-material-smoke-source", run,
        L"Y:\\Waymark Outlands Build Work\\wm14-synthetic-material-fixture", fixture};
    std::array<ReadPin,6> pins;
    for (size_t i=0;i<pins.size();++i) if (!pins[i].open(dirs[i],true)) return report("reject reason=directory_pin\n",2);
    ReadPin image, material;
    std::array<unsigned char,141> bytes{};
    if (!image.open(exe,false) || !approved(args.values[2],image)) return report("reject reason=owner_event_or_image\n",2);
    if (!absent(std::wstring(run)+L"\\commandline.txt") ||
        !absent(L"Y:\\Waymark Outlands Build Work\\rsg248-synthetic-material-smoke-source\\commandline.txt"))
        return report("reject reason=commandline_file\n",2);
    if (!inventory() || !prior::read_pinned(std::wstring(fixture)+L"\\gamemtl.xr",material,bytes,sha))
        return report("reject reason=fixture_inventory_or_hash\n",2);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    Debug._initialize(true);
    Debug.set_crashhandler([](){ TerminateProcess(GetCurrentProcess(),3); });
    Core._initialize("rsg248_synthetic_material_smoke", nullptr, FALSE);
    FS._initialize(CLocatorAPI::flTargetFolderOnly, fixture_ansi, nullptr);
    FS.append_path("$game_data$", fixture_ansi, nullptr, FALSE);
    bool ok = FS.matches_indexed_loose_file("$game_data$", "gamemtl.xr", fixture_file, 141);
    if (ok)
    {
        GMLib.Load();
        ok = GMLib.CountMaterial() == 1;
        if (ok)
        {
            SGameMtl* mat = GMLib.GetMaterialByIdx(0);
            ok = mat && mat->GetID() == 0 && !xr_strcmp(mat->m_Name.c_str(), "wm14_synthetic_contact") &&
                mat->Flags.get() == 0 && mat->fPHFriction == 1.f && mat->fPHDamping == 1.f &&
                mat->fPHSpring == 1.f && mat->fPHBounceStartVelocity == 0.f && mat->fPHBouncing == 0.1f &&
                mat->fShootFactor == 0.f && mat->fBounceDamageFactor == 1.f;
        }
        GMLib.Unload();
        ok = ok && GMLib.CountMaterial() == 0;
    }
    Core._destroy();
    return ok ? report("pass synthetic_material count=1 id=0 fields=pass unloaded=1 core_destroyed=1\n",0) :
        report("reject reason=material_load_or_fields\n",2);
}
inline bool try_run(int& status) noexcept
{
    const Arguments args;
    if (!opt_in_count(args,flag)) return false;
    try { status=run_check(args); } catch (...) { status=report("reject reason=exception\n",2); }
    return true;
}
}
