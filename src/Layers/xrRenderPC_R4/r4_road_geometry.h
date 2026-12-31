#pragma once

#include "road_r4_vertices.h"

#include <memory>

struct ID3D11Buffer;

namespace rsg::road_visual
{
class R4RoadGeometry final
{
public:
    struct ChunkView
    {
        Material material;
        ID3D11Buffer* vertices;
        ID3D11Buffer* indices;
        std::uint32_t vertex_count;
        std::uint32_t index_count;
        std::array<double, 3> origin;
    };

    R4RoadGeometry();
    ~R4RoadGeometry();
    R4RoadGeometry(const R4RoadGeometry&) = delete;
    R4RoadGeometry& operator=(const R4RoadGeometry&) = delete;

    // R4 owner thread with a live device and resource manager. The caller
    // supplies the accepted static flat LQ pass's exact VS signature blob.
    HRESULT create(const RoadOgfPair& bytes, ID3DBlob* signature);
    SDeclaration* declaration() const noexcept;
    std::optional<ChunkView> chunk(std::size_t cell, std::size_t child) const noexcept;

    // Clear backend bindings before release, and release before reset/unload.
    void clear() noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
};
}
