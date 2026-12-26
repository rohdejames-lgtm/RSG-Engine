#include "stdafx.h"

#include "../xrRender/du_cone.h"
#include "../xrRenderDX10/dx10BufferUtils.h"

/*
Fvector du_cone_vertices[DU_CONE_NUMVERTEX]=
{
	0.0000f,    0.0000f, 0.0000f,
	0.5000f,   0.0000f,	 1.0000f,
	0.4619f,   0.1913f,	 1.0000f,
	0.3536f,   0.3536f,	 1.0000f,
	0.1913f,   0.4619f,	 1.0000f,
	-0.0000f,  0.5000f,	 1.0000f,
	-0.1913f,  0.4619f,	 1.0000f,
	-0.3536f,  0.3536f,	 1.0000f,
	-0.4619f,  0.1913f,	 1.0000f,
	-0.5000f,  -0.0000f, 1.0000f,
	-0.4619f,  -0.1913f, 1.0000f,
	-0.3536f,  -0.3536f, 1.0000f,
	-0.1913f,  -0.4619f, 1.0000f,
	0.0000f,   -0.5000f, 1.0000f,
	0.1913f,   -0.4619f, 1.0000f,
	0.3536f,   -0.3536f, 1.0000f,
	0.4619f,   -0.1913f, 1.0000f,
	0.0000f,   0.0000f,	 1.0000f+EPS_L
};
u16 du_cone_faces[DU_CONE_NUMFACES*3]=
{
	0,	2,	1,
	0,	3,	2,
	0,	4,	3,
	0,  5,	4,
	0,	6,	5,
	0,  7,  6,
	0,  8,  7,
	0,  9,  8,
	0, 10,  9,
	0, 11, 10,
	0, 12, 11,
	0, 13, 12,
	0, 14, 13,
	0, 15, 14,
	0, 16, 15,
	0,  1, 16,
	17, 1, 2,
	17, 2, 3,
	17, 3, 4,
	17, 4, 5,
	17, 5, 6,
	17, 6, 7,
	17, 7, 8,
	17, 8, 9,
	17, 9, 10,
	17,10, 11,
	17,11, 12,
	17,12, 13,
	17,13, 14,
	17,14, 15,
	17,15, 16,
	17,16, 1
};
*/

void CRenderTarget::accum_spot_geom_create()
{
	//	u32	dwUsage				= D3DUSAGE_WRITEONLY;

	// vertices
	{
		u32 vCount = DU_CONE_NUMVERTEX;
		u32 vSize = 3 * 4;
		//R_CHK	(HW.pDevice->CreateVertexBuffer(
		//	vCount*vSize,
		//	dwUsage,
		//	0,
		//	D3DPOOL_MANAGED,
		//	&g_accum_spot_vb,
		//	0));
		//BYTE*	pData				= 0;
		//R_CHK						(g_accum_spot_vb->Lock(0,0,(void**)&pData,0));
		//CopyMemory				(pData,du_cone_vertices,vCount*vSize);
		//g_accum_spot_vb->Unlock	();

		R_CHK(dx10BufferUtils::CreateVertexBuffer( &g_accum_spot_vb, du_cone_vertices,vCount*vSize));
	}

	// Indices
	{
		u32 iCount = DU_CONE_NUMFACES * 3;

		//BYTE*	pData		= 0;
		//R_CHK				(HW.pDevice->CreateIndexBuffer(iCount*2,dwUsage,D3DFMT_INDEX16,D3DPOOL_MANAGED,&g_accum_spot_ib,0));
		//R_CHK				(g_accum_spot_ib->Lock(0,0,(void**)&pData,0));
		//CopyMemory		(pData,du_cone_faces,iCount*2);
		//g_accum_spot_ib->Unlock	();

		R_CHK(dx10BufferUtils::CreateIndexBuffer( &g_accum_spot_ib, du_cone_faces, iCount*2 ));
	}
}

void CRenderTarget::accum_spot_geom_destroy()
{
#ifdef DEBUG
	_SHOW_REF	("g_accum_spot_ib",g_accum_spot_ib);
#endif // DEBUG
	_RELEASE(g_accum_spot_ib);
#ifdef DEBUG
	_SHOW_REF	("g_accum_spot_vb",g_accum_spot_vb);
#endif // DEBUG
	_RELEASE(g_accum_spot_vb);
}

extern int ps_r2_lamp_mask_range;

namespace
{
// The flat end of the cone reaches beyond the range of the light: by 1 / cos of the half angle at its rim.
// These shapes are cut by planes that touch a ball around the light, so everything inside cone and ball stays inside.
// They lie in the space of du_cone and are for one degree each: a shape cut for a narrow cone fits every wider one.
constexpr u32 ReachSides = 16; // as du_cone
constexpr u32 ReachCuts = 3; // planes between the axis and the side
constexpr u32 ReachRings = ReachCuts + 1;
constexpr u32 ReachVertices = 2 + ReachSides * ReachRings;
constexpr u32 ReachFaces = 2 * ReachSides + 2 * ReachSides * (ReachRings - 1);
constexpr int ReachFirstAngle = 10; // half of the cone, in degrees
constexpr int ReachLastAngle = 75;
// Part of the range. accum_spot gives the shader .95 of it, where the light is down to zero; the rest is room
constexpr float ReachRadius = .97f;

void spot_reach_vertices(Fvector* out, float half_angle)
{
	// Radius and height of the rings for a light with range 1, from the side to the end
	float ring_r[ReachRings], ring_z[ReachRings];
	float s[ReachCuts + 1], c[ReachCuts + 1], d[ReachCuts + 1];
	const float flat = cosf(PI / float(ReachSides)); // the middle of a side is nearer to the axis than its corners
	for (u32 i = 0; i <= ReachCuts; ++i)
	{
		const float angle = half_angle * float(i) / float(ReachCuts);
		s[i] = sinf(angle);
		c[i] = cosf(angle);
		d[i] = ReachRadius * _sqrt(_sqr(s[i] / flat) + _sqr(c[i]));
	}
	const float slope = tanf(half_angle);
	ring_z[0] = d[ReachCuts] / (slope * s[ReachCuts] + c[ReachCuts]);
	ring_r[0] = ring_z[0] * slope;
	for (u32 i = 1; i < ReachRings; ++i)
	{
		// Where two neighbouring planes meet
		const u32 a = ReachCuts - i, b = a + 1;
		const float det = s[b] * c[a] - c[b] * s[a];
		ring_r[i] = (d[b] * c[a] - d[a] * c[b]) / det;
		ring_z[i] = (s[b] * d[a] - s[a] * d[b]) / det;
	}

	u32 v = 0;
	out[v++].set(0.f, 0.f, 0.f);
	for (u32 ring = 0; ring < ReachRings; ++ring)
	{
		const float r = ring_r[ring] / slope; // the rim of du_cone is at .5, for height 1
		for (u32 i = 0; i < ReachSides; ++i)
		{
			const Fvector& rim = du_cone_vertices[1 + i];
			out[v++].set(rim.x * r, rim.y * r, ring_z[ring]);
		}
	}
	out[v++].set(0.f, 0.f, ring_z[ReachRings - 1]);
}

// The same turning direction as du_cone_faces
void spot_reach_indices(u16* out)
{
	const auto face = [&out](u32 a, u32 b, u32 c)
	{
		*out++ = u16(a);
		*out++ = u16(b);
		*out++ = u16(c);
	};
	for (u32 i = 0; i < ReachSides; ++i)
	{
		const u32 next = (i + 1) % ReachSides;
		face(0, 1 + next, 1 + i);
		for (u32 ring = 0; ring + 1 < ReachRings; ++ring)
		{
			const u32 low = 1 + ring * ReachSides, high = low + ReachSides;
			face(high + i, low + i, low + next);
			face(high + i, low + next, high + next);
		}
		const u32 last = 1 + (ReachRings - 1) * ReachSides;
		face(ReachVertices - 1, last + i, last + next);
	}
}
}

void CRenderTarget::accum_spot_reach_geom_create()
{
	constexpr u32 shapes = u32(ReachLastAngle - ReachFirstAngle + 1);
	m_spot_reach.resize(shapes * ReachVertices);
	for (u32 i = 0; i < shapes; ++i)
		spot_reach_vertices(&m_spot_reach[i * ReachVertices], deg2rad(float(ReachFirstAngle + int(i))));
	R_CHK(dx10BufferUtils::CreateVertexBuffer(&g_accum_spot_reach_vb, m_spot_reach.data(), u32(m_spot_reach.size() * sizeof(Fvector))));

	u16 indices[ReachFaces * 3];
	spot_reach_indices(indices);
	R_CHK(dx10BufferUtils::CreateIndexBuffer(&g_accum_spot_reach_ib, indices, sizeof(indices)));
}

void CRenderTarget::accum_spot_reach_geom_destroy()
{
	_RELEASE(g_accum_spot_reach_ib);
	_RELEASE(g_accum_spot_reach_vb);
}

const Fvector* CRenderTarget::spot_mask_vertices(const light& L, u32& count) const
{
	// Lamps of the hands: a shader can move what they light
	const int angle = iFloor(rad2deg(L.cone * .5f));
	if (!ps_r2_lamp_mask_range || L.flags.bHudMode || angle < ReachFirstAngle)
	{
		count = DU_CONE_NUMVERTEX;
		return du_cone_vertices;
	}

	// Mods have a mask shader that moves vertices near the camera for cones of about 53 degrees: the whole cone there
	const float distance = L.position.distance_to(Device.vCameraPosition);
	if (_abs(2.f * tanf(L.cone * .5f) - 1.f) <= .02f && distance > L.range - .5f && distance < L.range + 1.5f)
	{
		count = DU_CONE_NUMVERTEX;
		return du_cone_vertices;
	}

	count = ReachVertices;
	return &m_spot_reach[u32(_min(angle, ReachLastAngle) - ReachFirstAngle) * ReachVertices];
}

// For the stencil mask of accum_spot. The light itself is still drawn with the whole cone, over the marked pixels only
void CRenderTarget::draw_spot_mask(CBackend& cmd_list, light* L)
{
	u32 count = 0;
	const Fvector* vertices = L->flags.type == IRender_Light::SPOT ? spot_mask_vertices(*L, count) : du_cone_vertices;
	if (vertices == du_cone_vertices)
	{
		draw_volume(cmd_list, L);
		return;
	}

	cmd_list.set_Geometry(g_accum_spot_reach);
	cmd_list.Render(D3DPT_TRIANGLELIST, u32(vertices - m_spot_reach.data()), 0, count, 0, ReachFaces);
}

struct Slice
{
	Fvector m_Vert[4];
};

void CRenderTarget::accum_volumetric_geom_create()
{
	//u32	dwUsage				= D3DUSAGE_WRITEONLY;

	// vertices
	{
		//	VOLUMETRIC_SLICES quads
		static const u32 vCount = VOLUMETRIC_SLICES * 4;
		u32 vSize = 3 * 4;
		//R_CHK	(HW.pDevice->CreateVertexBuffer(
		//	vCount*vSize,
		//	dwUsage,
		//	0,
		//	D3DPOOL_MANAGED,
		//	&g_accum_volumetric_vb,
		//	0));
		//BYTE*	pData				= 0;
		//R_CHK						(g_accum_volumetric_vb->Lock(0,0,(void**)&pData,0));
		//Slice	*pSlice = (Slice*)pData;
		//float t=0;
		//float dt = 1.0f/(VOLUMETRIC_SLICES-1);
		//for ( int i=0; i<VOLUMETRIC_SLICES; ++i)
		//{
		//pSlice[i].m_Vert[0] = Fvector().set(0,0,t);
		//	pSlice[i].m_Vert[1] = Fvector().set(0,1,t);
		//	pSlice[i].m_Vert[2] = Fvector().set(1,0,t);
		//	pSlice[i].m_Vert[3] = Fvector().set(1,1,t);
		//	t += dt;
		//}

		Slice pSlice[VOLUMETRIC_SLICES];

		float t = 0;
		float dt = 1.0f / (VOLUMETRIC_SLICES - 1);
		for (int i = 0; i < VOLUMETRIC_SLICES; ++i)
		{
			pSlice[i].m_Vert[0] = Fvector().set(0, 0, t);
			pSlice[i].m_Vert[1] = Fvector().set(0, 1, t);
			pSlice[i].m_Vert[2] = Fvector().set(1, 0, t);
			pSlice[i].m_Vert[3] = Fvector().set(1, 1, t);
			t += dt;
		}

		R_CHK(dx10BufferUtils::CreateVertexBuffer( &g_accum_volumetric_vb, &pSlice, vCount*vSize));
	}

	// Indices
	{
		const u32 iCount = VOLUMETRIC_SLICES * 6;

		//BYTE*	pData		= 0;
		//R_CHK				(HW.pDevice->CreateIndexBuffer(iCount*2,dwUsage,D3DFMT_INDEX16,D3DPOOL_MANAGED,&g_accum_volumetric_ib,0));
		//R_CHK				(g_accum_volumetric_ib->Lock(0,0,(void**)&pData,0));
		//u16 *pInd = (u16*) pData;
		//for ( u16 i=0; i<VOLUMETRIC_SLICES; ++i, pInd+=6)
		//{
		//	u16 basevert = i*4;
		//	pInd[0] = basevert;
		//	pInd[1] = basevert+1;
		//	pInd[2] = basevert+2;
		//	pInd[3] = basevert+2;
		//	pInd[4] = basevert+1;
		//	pInd[5] = basevert+3;
		//}
		//g_accum_volumetric_ib->Unlock	();

		BYTE Datap[iCount * 2];

		u16* pInd = (u16*)Datap;
		for (u16 i = 0; i < VOLUMETRIC_SLICES; ++i, pInd += 6)
		{
			u16 basevert = i * 4;
			pInd[0] = basevert;
			pInd[1] = basevert + 1;
			pInd[2] = basevert + 2;
			pInd[3] = basevert + 2;
			pInd[4] = basevert + 1;
			pInd[5] = basevert + 3;
		}

		R_CHK(dx10BufferUtils::CreateIndexBuffer( &g_accum_volumetric_ib, &Datap, iCount*2 ));

		//		R_CHK				(HW.pDevice->CreateIndexBuffer(iCount*2,dwUsage,D3DFMT_INDEX16,D3DPOOL_MANAGED,&g_accum_volumetric_ib,0));
	}
}

void CRenderTarget::accum_volumetric_geom_destroy()
{
#ifdef DEBUG
	_SHOW_REF	("g_accum_volumetric_ib",g_accum_volumetric_ib);
#endif // DEBUG
	_RELEASE(g_accum_volumetric_ib);
#ifdef DEBUG
	_SHOW_REF	("g_accum_volumetric_vb",g_accum_volumetric_vb);
#endif // DEBUG
	_RELEASE(g_accum_volumetric_vb);
}
