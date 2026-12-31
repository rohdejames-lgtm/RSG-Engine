#pragma once

// Include in xrGame after its precompiled header. Requires the checked-CDB patch.
#include "../xrCDB/rsg_wm14_wall_intact_geometry.h"
#include "rsg_ohio_cform_material_preflight.h"

namespace rsg::wm14_wall_intact
{
namespace material = rsg::ohio_cform_material;
static_assert(tail::stock_face_count == material::stock_count && tail::tail_face_count == material::tail_count);
static_assert(detail::crossing_faces == material::crossing_count);

struct Result
{
    Error error;
    u32 record = u32(-1);
    material::Result material_result{material::Error::none};
};

// Runs only on the isolated level writer, before any collision consumers.
// The caller owns the immutable opened CFORM, WMT and overlay through return,
// supplies sector zero from the authenticated renderer stream, and keeps
// the mounted GMLib stable through validation and remap.
inline Result CheckMountedCrossing(CLevel& level, const IReader& reader, const std::filesystem::path& wmt_path,
    bool sector_zero_present, const CrossingInput& crossing, std::optional<CDB::MODEL>& model)
{
    if (model)
        return {Error::already_ready};
    if (!sector_zero_present)
        return {Error::renderer_sector};
    if (!detail::MatchesCrossingDigest(crossing))
        return {Error::crossing_overlay};

    // This model belongs to the mounted load pins and cannot enter the stock publication path.
    Fbox bounds{};
    material::Result remap{material::Error::shape};
    detail::CrossingProbeAttributes probe_attributes;
    auto finish = [&](CDB::TRI* faces, u32 count)
    {
        material::MountedAttributes expected{};
        remap = material::RemapCrossingChecked(level, faces, count, sector_zero_present, expected);
        if (remap.error != material::Error::none)
            return false;
        probe_attributes = {expected.ground, expected.wall};
        return true;
    };
    const auto result = detail::PrepareGeometry(reader, wmt_path, model, bounds, finish, &crossing, &probe_attributes);
    if (result.error == Error::material_preflight)
        return {result.error, remap.face, remap};
    return {result.error, result.record};
}

// Loading-owner only. The private transfer moves the ready model without exposing its storage.
class Staging final
{
    friend class ::CLevel;

    std::optional<CDB::MODEL> model_;
    Fbox bounds_{};
    bool ready_ = false;
    const CLevel* prepared_level_ = nullptr;

    // Call only from an isolated CLevel writer at the pre-sound CFORM boundary
    // after the owned renderer input and quiescence checks have passed.
    bool PublishForLevelLoad(CLevel& level) noexcept
    {
        if (!ready_ || prepared_level_ != &level)
            return false;

        level.ObjectSpace.AdoptReadyWallIntactPreview(*model_, bounds_);
        model_.reset();
        ready_ = false;
        return true;
    }

    Result Discard(Result result)
    {
        model_.reset();
        return result;
    }

public:
    Staging() = default;
    Staging(const Staging&) = delete;
    Staging& operator=(const Staging&) = delete;

    bool Ready() const { return ready_; }

    // The caller must gate exact WM14/profile/stage/manifest, prove locator identity
    // with non-reparse ancestor and loose-file pins against replacement and writes,
    // own this initialized position-zero reader exclusively, and pin the approved
    // WMT path to its hashed immutable bytes. Hold those guarantees until return.
    // sector_zero_present must come from the checked paired renderer cohort. Hold
    // the same mounted GMLib stable across validation and its synchronous remap.
    // This stage calls no stock load, engine publication, or cache entry point.
    Result PrepareAfterAssetPinning(CLevel& level, const IReader& reader,
        const std::filesystem::path& wmt_path, bool sector_zero_present)
    {
        if (prepared_level_)
            return {Error::already_ready};
        if (!sector_zero_present)
            return {Error::renderer_sector};
        material::Result remap{material::Error::shape};
        auto finish = [&](CDB::TRI* faces, u32 count)
        {
            remap = material::RemapChecked(level, faces, count, sector_zero_present);
            return remap.error == material::Error::none;
        };
        const auto result = detail::PrepareGeometry(reader, wmt_path, model_, bounds_, finish);
        if (result.error == Error::material_preflight)
            return Discard({result.error, remap.face, remap});
        if (result.error != Error::none)
            return Discard({result.error, result.record});

        prepared_level_ = &level;
        ready_ = true;
        return {Error::none};
    }
};
}
