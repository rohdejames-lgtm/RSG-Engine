#pragma once

#include <algorithm>
#include <cstring>
#include <initializer_list>

#include "Level.h"
#include "../xrCDB/xrCDB.h"
#include "../xrEngine/GameMtlLib.h"

namespace rsg::ohio_cform_material
{
inline constexpr u32 stock_count = 31328714;
inline constexpr u32 tail_count = 512;
inline constexpr u32 crossing_count = 8;
inline constexpr u32 wall_faces[] = {24946416u, 24946417u, 24946864u, 24946865u};
inline constexpr u32 ground_raw = 0;
inline constexpr u32 wall_raw = 0x0000c050;
inline constexpr u32 no_face = u32(-1);

enum class Error
{
    none,
    shape,
    sector_zero_missing,
    material_library_count,
    material_library_record,
    default_missing,
    stock_material_id_limit,
    raw_seam_attributes,
    raw_wall_attributes,
    raw_tail_attributes,
    stock_sector,
    unknown_static_id,
    duplicate_static_id,
    runtime_index_limit,
    crossing_material_record,
    crossing_remap
};

struct Result
{
    Error error;
    u32 face = no_face;
    u32 value = 0;
};

struct MountedAttributes
{
    u32 ground;
    u32 wall;
};

inline u32 MappedAttributes(u16 index, const SGameMtl& material)
{
    CDB::TRI attributes{};
    attributes.material = index;
    attributes.suppress_shadows = material.Flags.is(SGameMtl::flSuppressShadows) ? 1 : 0;
    attributes.suppress_wm = material.Flags.is(SGameMtl::flSuppressWallmarks) ? 1 : 0;
    return attributes.dummy;
}

// The caller owns this unpublished array and the mounted GMLib for the
// entire synchronous validation and remap. Both remain stable until return.
// sector_zero_present comes from the paired renderer's checked sector table.
inline Result ValidateRaw(const CDB::TRI* tris, u32 count, bool sector_zero_present,
    MountedAttributes* crossing = nullptr)
{
    constexpr u32 fine_end = stock_count + tail_count;
    if (!tris || count != fine_end + (crossing ? crossing_count : 0))
        return {Error::shape, no_face, count};
    if (!sector_zero_present)
        return {Error::sector_zero_missing};

    // Stock GetMaterialByIdx verifies against a u16 cast of the full count.
    const u32 library_count = GMLib.CountMaterial();
    if (!library_count || library_count >= 0x10000u)
        return {Error::material_library_count, no_face, library_count};

    constexpr u16 id_count = 0x4000;
    constexpr u16 unknown = 0xffff;
    constexpr u16 duplicate = 0xfffe;
    constexpr u16 unrepresentable = 0xfffd;
    u16 indices[id_count];
    std::fill_n(indices, id_count, unknown);

    bool has_default = false;
    u32 index = 0;
    const auto end = GMLib.LastMaterial();
    for (auto it = GMLib.FirstMaterial(); it != end; ++it, ++index)
    {
        SGameMtl* const material = *it;
        if (!material || !*material->m_Name)
            return {Error::material_library_record, no_face, index};
        has_default = has_default || strcmpi(*material->m_Name, "default") == 0;
        if (material->Flags.test(SGameMtl::flDynamic))
            continue;

        const int raw_id = material->GetID();
        // Match the signed max_static_ID assertion in the stock callback.
        if (raw_id >= 0xffff)
            return {Error::stock_material_id_limit, no_face, static_cast<u32>(raw_id)};
        if (raw_id < 0 || raw_id >= id_count)
            continue;

        // Every accepted ID has exactly one static identity. Equal-ID sort
        // order cannot affect it, even when the stock translator sorts.
        u16& entry = indices[raw_id];
        if (entry != unknown)
            entry = duplicate;
        else
            entry = index < id_count ? static_cast<u16>(index) : unrepresentable;
    }
    if (!has_default)
        return {Error::default_missing};

    for (const u32 first : {1072u, 25754386u})
        for (u32 face = first; face < first + 16; ++face)
            if (tris[face].dummy != ground_raw)
                return {Error::raw_seam_attributes, face, tris[face].dummy};
    for (const u32 face : wall_faces)
        if (tris[face].dummy != wall_raw)
            return {Error::raw_wall_attributes, face, tris[face].dummy};
    for (u32 face = stock_count; face < fine_end; ++face)
        if (tris[face].dummy != ground_raw)
            return {Error::raw_tail_attributes, face, tris[face].dummy};
    for (u32 face = fine_end; face < count; ++face)
        if (tris[face].dummy != wall_raw)
            return {Error::raw_tail_attributes, face, tris[face].dummy};

    for (u32 face = 0; face < count; ++face)
    {
        const CDB::TRI& tri = tris[face];
        if (tri.sector != 0)
            return {Error::stock_sector, face, tri.sector};
        const u16 entry = indices[tri.material];
        if (entry == unknown)
            return {Error::unknown_static_id, face, tri.material};
        if (entry == duplicate)
            return {Error::duplicate_static_id, face, tri.material};
        if (entry == unrepresentable)
            return {Error::runtime_index_limit, face, tri.material};
    }
    if (crossing)
    {
        constexpr u32 wall_id = 80u;
        constexpr u32 ground_flags = 0x40002010u;
        constexpr u32 wall_flags = 0x20003c80u;
        static_assert(wall_flags & SGameMtl::flPassable);
        static_assert(wall_flags & SGameMtl::flActorObstacle);
        static_assert((wall_raw & 0x3fffu) == wall_id);

        // The exact file's two relevant records describe a solid floor and an
        // actor obstacle that other physics consumers can treat as passable.
        // Their identity is sufficient for a private CDB diagnostic only.
        const auto* ground = GMLib.GetMaterialByIdx(indices[ground_raw]);
        const auto* wall = GMLib.GetMaterialByIdx(indices[wall_id]);
        if (std::strcmp(*ground->m_Name, "default") != 0 || ground->Flags.get() != ground_flags)
            return {Error::crossing_material_record, no_face, ground_raw};
        if (std::strcmp(*wall->m_Name, "materials\\fake") != 0 || wall->Flags.get() != wall_flags)
            return {Error::crossing_material_record, no_face, wall_id};
        *crossing = {MappedAttributes(indices[ground_raw], *ground), MappedAttributes(indices[wall_id], *wall)};
    }
    return {Error::none};
}

inline Result RemapChecked(CLevel& level, CDB::TRI* tris, u32 count, bool sector_zero_present)
{
    const Result result = ValidateRaw(tris, count, sector_zero_present);
    if (result.error == Error::none)
        level.CLevel::Load_GameSpecific_CFORM(tris, count);
    return result;
}

inline Result RemapCrossingChecked(CLevel& level, CDB::TRI* tris, u32 count,
    bool sector_zero_present, MountedAttributes& expected)
{
    const Result raw = ValidateRaw(tris, count, sector_zero_present, &expected);
    if (raw.error != Error::none)
        return raw;
    level.CLevel::Load_GameSpecific_CFORM(tris, count);

    if (tris[1074].dummy != expected.ground)
        return {Error::crossing_remap, 1074, tris[1074].dummy};
    for (const u32 face : wall_faces)
        if (tris[face].dummy != expected.wall)
            return {Error::crossing_remap, face, tris[face].dummy};
    for (u32 face = stock_count; face < stock_count + tail_count; ++face)
        if (tris[face].dummy != expected.ground)
            return {Error::crossing_remap, face, tris[face].dummy};
    for (u32 face = stock_count + tail_count; face < count; ++face)
        if (tris[face].dummy != expected.wall)
            return {Error::crossing_remap, face, tris[face].dummy};
    return {Error::none};
}
}
