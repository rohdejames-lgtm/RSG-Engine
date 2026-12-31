#include "stdafx.h"
#include "r4_road_pilot_owner.h"

#include <bcrypt.h>
#include <cmath>
#include <filesystem>
#include <memory>
#include <string_view>
#include <utility>

#pragma comment(lib, "bcrypt.lib")

namespace
{
namespace road = rsg::road_visual;
namespace fs = std::filesystem;

struct Fixture
{
    const wchar_t* file;
    DWORD length;
    std::string_view sha256;
};

constexpr Fixture fixtures[] = {
    {L"wmk_loners_road_cell_0.ogf", 16768, "F80673453DF2946D4B0B22DEB2F3FAB52CC26752EB092090BD1C090FCAC0654B"},
    {L"wmk_loners_road_cell_1.ogf", 24966, "E59B1B7C41F7E7CDF69212336B52AFAD081378A3E6DD98E85C374E621A5AE590"},
    {L"access_asphalt.dds", 1048704, "03761D30E7874B91A2CC68B4A49AA0E9C3DD3ABAEC303724C95BF35859021DA8"},
    {L"access_gravel.dds", 262272, "2F0C18B5D3CFB21BC73C35A4913297B352E0882B72501E87A8251B8F1C60D103"},
    {L"access_ground.dds", 65664, "74359A38DF6F5485D22E5BB4D5FF6FD6A7BAB95C0AD4A55A5C8450CECAE7F623"},
};

struct ReadHandle
{
    HANDLE value;
    ~ReadHandle() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};

bool pinned_read(const fs::path& directory, const Fixture& fixture, std::vector<std::uint8_t>& bytes)
{
    const auto path = directory / fixture.file;
    const ReadHandle file{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
        nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr)};
    BY_HANDLE_FILE_INFORMATION info{};
    if (file.value == INVALID_HANDLE_VALUE || GetFileType(file.value) != FILE_TYPE_DISK ||
        !GetFileInformationByHandle(file.value, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
        info.nFileSizeHigh || info.nFileSizeLow != fixture.length)
        return false;

    bytes.resize(fixture.length);
    DWORD length = 0;
    if (!ReadFile(file.value, bytes.data(), fixture.length, &length, nullptr) || length != fixture.length)
        return false;

    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        return false;
    std::array<UCHAR, 32> digest{};
    const auto status = BCryptHash(algorithm, nullptr, 0, bytes.data(), length,
        digest.data(), static_cast<ULONG>(digest.size()));
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (status < 0)
        return false;

    constexpr char hex[] = "0123456789ABCDEF";
    for (std::size_t index = 0; index < digest.size(); ++index)
    {
        if (fixture.sha256[index * 2] != hex[digest[index] >> 4] ||
            fixture.sha256[index * 2 + 1] != hex[digest[index] & 15])
            return false;
    }
    return true;
}

fs::path fixture_directory(const wchar_t* approved_private_profile)
{
    if (!approved_private_profile || !FS.path_exist("$app_data_root$"))
        return {};
    const fs::path approved(approved_private_profile);
    if (!approved.is_absolute() || approved.root_name().native().size() != 2 ||
        approved.root_name().native()[1] != L':' || approved == approved.root_path() ||
        approved != approved.lexically_normal() || approved.filename().empty())
        return {};

    string_path active_profile{};
    FS.update_path(active_profile, "$app_data_root$", "");
    auto active = fs::path(active_profile).lexically_normal();
    if (active.filename().empty())
        active = active.parent_path();
    if (_wcsicmp(active.c_str(), approved.c_str()) != 0)
        return {};

    const auto directory = active / L"road-pilot";
    for (auto parent = directory; parent != parent.root_path(); parent = parent.parent_path())
    {
        const auto attributes = GetFileAttributesW(parent.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY) ||
            (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
            return {};
    }
    return directory;
}

bool same_matrix(const Fmatrix& actual, const Fmatrix& expected, bool view)
{
    for (unsigned row = 0; row < 4; ++row)
    {
        const float tolerance = view && row == 3 ? 0.01f : 0.00002f;
        for (unsigned column = 0; column < 4; ++column)
        {
            if (!(std::fabs(actual.m[row][column] - expected.m[row][column]) <= tolerance))
                return false;
        }
    }
    return true;
}

bool approved_camera(CBackend& commands, CRender::RoadPilotPose pose)
{
    if (Device.dwWidth != 1920 || Device.dwHeight != 1080 ||
        RImplementation.Target->get_width(commands) != 1920 ||
        RImplementation.Target->get_height(commands) != 1080)
        return false;

    Fvector eye, direction, up;
    eye.set(-3482.f, 160.f, -430.f);
    if (pose == CRender::RoadPilotPose::facing)
        direction.set(0.f, -18.f, 16.f);
    else if (pose == CRender::RoadPilotPose::rear)
        direction.set(0.f, 0.f, -50.f);
    else
        return false;
    direction.normalize();
    up.set(0.f, 1.f, 0.f);
    Fmatrix view, projection;
    view.build_camera_dir(eye, direction, up);
    projection.build_projection(deg2rad(70.f), 1080.f / 1920.f, .1f, 150.f);
    return same_matrix(Device.mView, view, true) && same_matrix(Device.mProject, projection, false) &&
        same_matrix(commands.xforms.m_v, view, true) && same_matrix(commands.xforms.m_p, projection, false);
}
}

struct CRender::RoadPilotState
{
    RoadPilotApproval approval;
    road::RoadOgfPair ogf;
    road::RoadDds dds;
};

HRESULT CRender::arm_road_pilot(const RoadPilotApproval& approval, const wchar_t* approved_private_profile) noexcept
{
    // The owned fixture calls from the same thread that enters the immediate renderer.
    // Each accepted request owns one frame and cannot be replaced in that frame.
    if (m_road_pilot && m_road_pilot->approval.frame != Device.dwFrame)
        disarm_road_pilot();
    if (!approval.enabled)
    {
        disarm_road_pilot();
        return S_FALSE;
    }
    if (!approval.primary_viewport || !approval.level || approval.level != g_pGameLevel ||
        approval.frame != Device.dwFrame || Device.m_SecondViewport.IsSVPFrame() ||
        (approval.pose != RoadPilotPose::facing && approval.pose != RoadPilotPose::rear))
        return E_INVALIDARG;
    if (!b_loaded || m_bFirstFrameAfterReset || !Target || o.dx10_msaa ||
        !m_junction_materials[0]._get() ||
        (m_road_pilot_accepted && m_road_pilot_accepted_frame == approval.frame))
        return E_UNEXPECTED;

    try
    {
        const auto directory = fixture_directory(approved_private_profile);
        if (directory.empty())
            return E_ACCESSDENIED;
        auto candidate = std::make_unique<RoadPilotState>();
        auto& ogf = candidate->ogf;
        auto& dds = candidate->dds;
        std::vector<std::uint8_t>* buffers[]{&ogf[0], &ogf[1], &dds.asphalt, &dds.gravel, &dds.ground};
        static_assert(std::size(buffers) == std::size(fixtures));
        for (std::size_t index = 0; index < std::size(fixtures); ++index)
        {
            if (!pinned_read(directory, fixtures[index], *buffers[index]))
                return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
        }

        candidate->approval = approval;
        m_road_pilot = candidate.release();
        m_road_pilot_accepted = true;
        m_road_pilot_accepted_frame = approval.frame;
        return S_OK;
    }
    catch (const std::bad_alloc&)
    {
        return E_OUTOFMEMORY;
    }
    catch (...)
    {
        return E_FAIL;
    }
}

void CRender::disarm_road_pilot() noexcept
{
    delete std::exchange(m_road_pilot, nullptr);
}

void CRender::render_road_pilot(CBackend& commands)
{
    std::unique_ptr<RoadPilotState> state(std::exchange(m_road_pilot, nullptr));
    if (!state)
        return;
    const auto& approval = state->approval;
    if (!b_loaded || !Target || o.dx10_msaa || &commands != &RCache ||
        commands.context_id != CHW::IMM_CTX_ID || approval.level != g_pGameLevel ||
        approval.frame != Device.dwFrame || Device.m_SecondViewport.IsSVPFrame() ||
        !m_junction_materials[0]._get() || !approved_camera(commands, approval.pose))
    {
        Msg("! [RSG-ROAD-PILOT] event=gate_rejected approved_frame=%u active_frame=%u",
            approval.frame, Device.dwFrame);
        return;
    }

    const road::R4RoadPilotInputs inputs{state->ogf, state->dds, m_junction_materials[0]};
    const auto result = road::draw_road_pilot_frame(commands, {true, approval.level, approval.frame}, &inputs);
    Msg("[RSG-ROAD-PILOT] event=returned frame=%u pose=%s hr=0x%08x draws=%u,%u triangles=%u,%u",
        approval.frame, approval.pose == RoadPilotPose::facing ? "facing" : "rear",
        static_cast<unsigned>(result.status), result.draws[0], result.draws[1],
        result.triangles[0], result.triangles[1]);
}

