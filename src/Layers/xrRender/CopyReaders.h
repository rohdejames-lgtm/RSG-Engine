#pragma once
#include <atomic>

// Some full-screen copies are made for certain shaders only: the upscaled position and heat for night vision, heat
// vision and scopes (r2_ssfx_pos_when_read), the depth for the glass of 3D scopes (r2_copies_when_read). They can be
// left out while none of those is drawn, but only if nobody else reads them. So every shader pass that is built
// tells here which of them it binds. A texture that the code of a shader never samples is not in its table and is
// not bound, so a pass that binds none cannot read one. A mod's shader that binds one counts from then on.
namespace CopyReaders
{
	enum : u32
	{
		pos_fakescope = 1, // the pass of the 2D scope (r__fakescope) samples the position or heat copy
		pos_other = 2, // a shader that is not night vision, heat vision or a scope does: the copy is made in every frame
		zb_combine = 4, // the last pass of the frame samples the scope depth copy
		zb_other = 8, // a shader that is not the glass of a scope does: that copy is made in every frame
	};
	inline std::atomic<u32> seen{0};
}
