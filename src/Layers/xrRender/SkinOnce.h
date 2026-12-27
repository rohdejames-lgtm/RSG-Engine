#pragma once

// r2_lamp_skin_once: a body is skinned once in a frame and the shadow maps of all lamps draw it from the result.
//
// The render thread runs the shadow vertex shader of the game once for each mesh of a body, with world, view and
// projection set to identity, and keeps the place it gives out for each vertex (stream output, nothing is drawn).
// The order of the vertices stays, so the index lists of the mesh still fit. The maps are then drawn with a vertex
// shader that only multiplies the kept place with world * view * projection of the lamp.
//
// Only for a vertex shader that has passed a test: its own picture of a mesh must be the same as the picture made
// from the kept places, for two sets of matrices. Until then, and wherever something does not fit, the old way.
//
// Recorders of lamp lists (r2_mt_lamps_ahead) ask for a body under the lock of its skeleton. A list is played only
// after the render thread has skinned the bodies it draws (prepare).
//
// A body is kept only where that pays: the lamps of the frame before must have asked for clearly more vertices of
// it than are skinned for the buffer (pays). Only the first vertices that the draws of that frame needed are skinned.

struct SVS;
struct SDeclaration;
class CBackend;
class R_constant_table;

namespace skin_once
{
constexpr u32 NoJob = u32(-1);

// One mesh of one body in this frame, as the first recorder found it
struct Request
{
	SVS* vs; // the shadow shader of the game
	R_constant_table* constants; // of its pass
	SDeclaration* format;
	ID3DVertexBuffer* vertices;
	u32 stride;
	u32 count; // the first vertices of the mesh, as many as are skinned
	const Fvector4* rows; // the bones, copied here
	u32 row_count;
	bool rest_unused;
};

// How a draw goes through render_queue_range and CSkeletonX::_Render
struct Use
{
	SVS* vs; // of the game; null: not asked for
	R_constant_table* constants;
	bool test; // the shader is not tested yet: draw the old way and hand the mesh in for the test
	bool plain; // the caller has set shader() and no pixel shader, as the body was drawn from the kept places last
	bool drawn; // out: drawn from the kept places. The shaders of the way the draw went are set then
};

enum Mode : u32 { Off, Draw, Test };

// For a new vertex shader: what keeps its places, null if it reads more than matrices and bones. Any thread
ID3DGeometryShader* make_capture(const void* code, u32 size, ID3DShaderReflection* reflection,
                                 const R_constant_table& constants);

// Recorders
Mode mode(SVS* vs); // what a draw with this shader may do now
u32 stamp(); // of the frame; what a body keeps is good while it is the same
SVS* shader(); // the one that draws from the kept places
// True if skinning count vertices once is cheaper than what the lamps asked for in the frame before (asked: the
// vertices of all its draws together)
bool pays(u32 asked, u32 count);
u32 add(const Request& request, u32& offset); // NoJob: no room, the old way
u32 add_test(const Request& request);
// Sets shader(), its constants and no pixel shader
void draw(CBackend& cmd_list, u32 job, u32 offset, ID3DIndexBuffer* indices, u32 vertices, u32 first_index,
          u32 triangles);

// Render thread
void begin(); // before the recorders of a pass start
void prepare(const xr_vector<u32>& bodies); // before a list is played
void end(); // after the last list of a pass
void release(); // device reset, level change, end
}
