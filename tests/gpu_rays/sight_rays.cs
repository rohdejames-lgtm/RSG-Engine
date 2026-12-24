// Experiment, not used by the game (docs/gpu-offload.md): sight rays against the level's collision mesh, many at once.
// The answer is that of CObjectSpace::RayQuery with the callback of Vision::o_trace: the transparency
// of all front faces on the ray multiplied, stopping when too little is left. Box and triangle tests
// are those of xrCDB/xrCDB_ray.cpp. Compared with the engine's code by tests/gpu_rays.

struct Node
{
	float3 lo;
	uint first; // bit 31: triangle, else node
	float3 hi;
	uint second;
};

struct Vertex
{
	float x, y, z;
};

struct Ray
{
	float3 start;
	float range;
	float3 dir;
	float threshold;
};

struct Answer
{
	float left; // transparency left, -1 = not answered
	uint blocker; // the opaque triangle that ended the ray, else ~0
};

StructuredBuffer<Node> s_nodes : register(t0);
StructuredBuffer<uint4> s_tris : register(t1); // vertices, material
StructuredBuffer<Vertex> s_verts : register(t2);
StructuredBuffer<float> s_transparency : register(t3); // by material
StructuredBuffer<Ray> s_rays : register(t4);
RWStructuredBuffer<Answer> u_answers : register(u0);

cbuffer sight_rays : register(b0)
{
	uint ray_count;
	uint3 sight_rays_unused;
};

#define STACK_SIZE 64

float3 vertex_of(uint i)
{
	Vertex v = s_verts[i];
	return float3(v.x, v.y, v.z);
}

bool box_hit(Node n, float3 start, float3 inv_dir, float range)
{
	const float inf = asfloat(0x7f800000);
	float3 l1 = (n.lo - start) * inv_dir;
	float3 l2 = (n.hi - start) * inv_dir;
	// Not simply min and max of the two: 0 * infinity must drop out, as in isect_sse
	float3 far3 = max(min(l1, inf), min(l2, inf));
	float3 near3 = min(max(l1, -inf), max(l2, -inf));
	float t_far = min(far3.x, min(far3.y, far3.z));
	float t_near = max(near3.x, max(near3.y, near3.z));
	return t_far >= 0 && t_far >= t_near && t_near <= range;
}

// Front faces only
bool tri_hit(uint4 t, float3 start, float3 dir, float range)
{
	float3 p0 = vertex_of(t.x);
	float3 edge1 = vertex_of(t.y) - p0;
	float3 edge2 = vertex_of(t.z) - p0;
	float3 pvec = cross(dir, edge2);
	float det = dot(edge1, pvec);
	if (!(det >= 0.00001))
		return false;
	float3 tvec = start - p0;
	float u = dot(tvec, pvec);
	if (u < 0 || u > det)
		return false;
	float3 qvec = cross(tvec, edge1);
	float v = dot(dir, qvec);
	if (v < 0 || u + v > det)
		return false;
	float at = dot(edge2, qvec) * (1.0 / det);
	return at > 0 && at <= range;
}

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= ray_count)
		return;

	Ray ray = s_rays[id.x];
	float3 inv_dir = 1.0 / ray.dir;
	uint stack[STACK_SIZE];
	uint depth = 0;
	uint current = 0;
	Answer answer;
	answer.left = 1;
	answer.blocker = 0xffffffff;

	[loop] while (true)
	{
		if (current & 0x80000000)
		{
			uint4 t = s_tris[current & 0x7fffffff];
			if (tri_hit(t, ray.start, ray.dir, ray.range))
			{
				float transparency = s_transparency[t.w];
				answer.left *= transparency;
				if (!(answer.left > ray.threshold))
				{
					if (transparency == 0)
						answer.blocker = current & 0x7fffffff;
					break;
				}
			}
		}
		else
		{
			Node n = s_nodes[current];
			if (box_hit(n, ray.start, inv_dir, ray.range))
			{
				if (depth == STACK_SIZE)
				{
					answer.left = -1; // too deep a tree: the processor answers
					break;
				}
				stack[depth++] = n.second;
				current = n.first;
				continue;
			}
		}
		if (depth == 0)
			break;
		current = stack[--depth];
	}
	u_answers[id.x] = answer;
}
