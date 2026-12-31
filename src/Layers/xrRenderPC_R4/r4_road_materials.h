#pragma once

#include "road_ogf_reader.h"
#include "../xrRender/Shader.h"

namespace rsg::road_visual
{
struct RoadDds
{
    std::vector<std::uint8_t> asphalt;
    std::vector<std::uint8_t> gravel;
    std::vector<std::uint8_t> ground;
};

// Own within the immediate renderer, before and after its reset boundaries.
// The caller keeps the registered donor alive through the lifetime of this set.
class R4RoadMaterials final
{
public:
    R4RoadMaterials() = default;
    R4RoadMaterials(const R4RoadMaterials&) = delete;
    R4RoadMaterials& operator=(const R4RoadMaterials&) = delete;

    // The caller owns stable bytes for this synchronous call.
    // donor is the output of the .52 CBlender_deffer_flat fixture.
    HRESULT create(const RoadDds& bytes, const ref_shader& donor);

    // Execute one synchronous G-buffer draw on RCache. The callback must only
    // set geometry/transform and issue the draw. It must not re-enter or reset.
    using Draw = void (*)(CBackend&, void*);
    bool draw(Material material, Draw submit, void* data);

    // Drop these references before reset, level unload or ResourceManager teardown.
    void clear();

    // Recipe metadata for the three accepted materials. The stock pass cannot apply it.
    static std::optional<std::array<float, 3>> recipe_tint(Material material) noexcept;

private:
    std::array<ref_selement, 3> elements_;
};
}
