#pragma once

namespace RenderContext
{
// Shared CPU graph capacity for shadow traversal and light batching.
constexpr u32 SunCascadeCount = 3;
constexpr u32 AuxiliaryContextCount = 1;
constexpr u32 ShadowContextCount = SunCascadeCount + AuxiliaryContextCount;

#ifdef USE_DX11
// Main-view recordings overlap the shadow graphs and never borrow their slots.
constexpr u32 DetailContext = ShadowContextCount;
constexpr u32 SceneStaticFirst = DetailContext + 1;
constexpr u32 SceneStaticCount = 3;
constexpr u32 SceneDynamicFirst = SceneStaticFirst + SceneStaticCount;
constexpr u32 SceneDynamicCount = 3; // only the first one without r2_mt_render_dynamic
constexpr u32 DeferredContextCount = SceneDynamicFirst + SceneDynamicCount;
constexpr u32 ContextCount = DeferredContextCount + 1;
// r2_mt_lamps_ahead: all contexts but one, which the render thread keeps, and without the task of the render thread itself
constexpr u32 LampTaskCount = DeferredContextCount - 2;
#endif
} // namespace RenderContext
