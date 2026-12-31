#include "stdafx.h"
#include "r4_road_pilot_owner.h"

#include <new>

namespace rsg::road_visual
{
namespace
{
constexpr std::array<std::size_t, road_cell_count> child_counts{5, 8};
constexpr std::array<u32, road_cell_count> triangle_counts{155, 231};
constexpr std::array<std::array<double, 3>, road_cell_count> cell_origins{{
    {-3498., 0., -422.}, {-3482., 0., -422.}
}};

struct ChunkDraw
{
    SDeclaration* declaration;
    const R4RoadGeometry::ChunkView& chunk;
    const Fmatrix& world;
};

void draw_chunk(CBackend& commands, void* data)
{
    const auto& draw = *static_cast<const ChunkDraw*>(data);
    commands.set_xform_world(draw.world);
    commands.set_xform_world_prev(draw.world);
    commands.set_CullMode(CULL_NONE);
    commands.set_Format(draw.declaration);
    commands.set_Vertices(draw.chunk.vertices, sizeof(R4Vertex));
    commands.set_Indices(draw.chunk.indices);
    commands.Render(D3DPT_TRIANGLELIST, 0, 0, draw.chunk.vertex_count, 0, draw.chunk.index_count / 3);
}

struct EndDraw
{
    CBackend& commands;
    ID3D11DeviceContext& context;
    const Fmatrix world = commands.xforms.m_w;
    const Fmatrix previous_world = commands.xforms.m_w_prev;

    ~EndDraw()
    {
        commands.set_Vertices(nullptr, 0);
        commands.set_Indices(nullptr);
        commands.set_Format(nullptr);
        // set_Format clears the backend mirror. D3D11 still owns the bound layout.
        context.IASetInputLayout(nullptr);
        commands.set_xform_world(world);
        commands.set_xform_world_prev(previous_world);
        commands.set_CullMode(CULL_CCW);
    }
};
}

R4RoadPilotResult draw_road_pilot_frame(CBackend& commands, const R4RoadPilotFrame& frame,
    const R4RoadPilotInputs* inputs)
{
    R4RoadPilotResult result{S_FALSE};
    if (!frame.enabled || !frame.approved_level || g_pGameLevel != frame.approved_level ||
        Device.dwFrame != frame.approved_frame || Device.m_SecondViewport.IsSVPFrame())
        return result;

    result.status = E_UNEXPECTED;
    if (&commands != &RCache || commands.context_id != CHW::IMM_CTX_ID || !HW.pDevice ||
        !RImplementation.Target || RImplementation.o.dx10_msaa)
        return result;
    auto* const context = HW.get_context(CHW::IMM_CTX_ID);
    if (!context)
        return result;

    result.status = E_INVALIDARG;
    if (!inputs || !inputs->stock_flat_donor)
        return result;
    const auto& flat = inputs->stock_flat_donor->E[SE_R2_NORMAL_LQ];
    if (!flat || flat->passes.size() != 1 || !flat->passes[0] || !flat->passes[0]->vs ||
        !flat->passes[0]->vs->signature || !flat->passes[0]->vs->signature->signature)
        return result;

    try
    {
        R4RoadMaterials materials;
        R4RoadGeometry geometry;
        result.status = materials.create(inputs->dds, inputs->stock_flat_donor);
        if (FAILED(result.status))
            return result;
        result.status = geometry.create(inputs->ogf, flat->passes[0]->vs->signature->signature);
        if (FAILED(result.status))
            return result;

        auto* const declaration = geometry.declaration();
        if (!declaration)
        {
            result.status = E_FAIL;
            return result;
        }

        std::array<R4RoadGeometry::ChunkView, child_counts[0] + child_counts[1]> chunks;
        std::size_t cursor = 0;
        for (std::size_t cell = 0; cell < road_cell_count; ++cell)
        {
            u32 triangles = 0;
            for (std::size_t child = 0; child < child_counts[cell]; ++child)
            {
                const auto chunk = geometry.chunk(cell, child);
                if (!chunk || chunk->origin != cell_origins[cell] || !chunk->vertices || !chunk->indices ||
                    !chunk->index_count || chunk->index_count % 3 ||
                    chunk->vertex_count != chunk->index_count || texture_alias(chunk->material).empty())
                {
                    result.status = E_FAIL;
                    return result;
                }
                chunks[cursor++] = *chunk;
                triangles += chunk->index_count / 3;
            }
            if (triangles != triangle_counts[cell] || geometry.chunk(cell, child_counts[cell]))
            {
                result.status = E_FAIL;
                return result;
            }
        }

        // The guard unwinds before geometry and materials on every return.
        const EndDraw detach{commands, *context};
        RImplementation.Target->bind_scene_targets(commands);
        RImplementation.rmNormal(commands);
        cursor = 0;
        for (std::size_t cell = 0; cell < road_cell_count; ++cell)
        {
            const auto& origin = cell_origins[cell];
            Fmatrix world;
            world.translate(float(origin[0]), float(origin[1]), float(origin[2]));
            for (std::size_t child = 0; child < child_counts[cell]; ++child)
            {
                const auto& chunk = chunks[cursor++];
                ChunkDraw draw{declaration, chunk, world};
                if (!materials.draw(chunk.material, draw_chunk, &draw))
                {
                    result.status = E_FAIL;
                    return result;
                }
                ++result.draws[cell];
                result.triangles[cell] += chunk.index_count / 3;
            }
        }
        result.status = HW.pDevice->GetDeviceRemovedReason();
    }
    catch (const std::bad_alloc&)
    {
        result.status = E_OUTOFMEMORY;
    }
    catch (...)
    {
        result.status = E_FAIL;
    }
    return result;
}
}
