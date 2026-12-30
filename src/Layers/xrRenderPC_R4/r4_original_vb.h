#pragma once

// Original level VB ownership is per buffer. The level keeps the index buffers,
// shaders and alternate geometry. Normal visuals retain only the original ID.
namespace rsg_original_vb
{
bool deferred(u32 id);
bool bind(CBackend& commands, u32 id, ID3DIndexBuffer* indices);
void end_frame();
}
