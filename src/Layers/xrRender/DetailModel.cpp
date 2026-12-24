#include "stdafx.h"
#pragma hdrstop
#include "detailmodel.h"
#include "DetailManager.h"

#if defined(USE_DX11)
#include "../xrRenderDX10/dx10BufferUtils.h"
#endif

struct	vertHW
{
	Fvector4 pos_frac;
	Fvector2 uv;
};

// TEXCOORD1 and 2 serve v_detail of our common_iostructs.h, which names both formats.
// A shader uses one of them, but the input layout must have every declared element.
static D3DVERTEXELEMENT9 dwDecl[] =
{
	{ 0, 0,  D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 }, // pos.frac
	{ 0, 16, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 }, // uv
	{ 0, 16, D3DDECLTYPE_SHORT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 1 }, // not read
	{ 0, 16, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 2 }, // uv
	D3DDECL_END()
};

#if defined(USE_DX11)
static D3DVERTEXELEMENT9 dwDeclOld[] =
{
	{ 0, 0,  D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 }, // pos
	{ 0, 12, D3DDECLTYPE_SHORT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 }, // u, v, height, 4 * blade
	{ 0, 12, D3DDECLTYPE_SHORT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 1 }, // the same
	{ 0, 12, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 2 }, // not read
	D3DDECL_END()
};
#endif

CDetail::~CDetail()
{
}

void CDetail::Unload()
{
	if (vertices)
	{
		xr_free(vertices);
		vertices = 0;
	}
	if (indices)
	{
		xr_free(indices);
		indices = 0;
	}
	shader.destroy();

	//LVutner: Release (per-object) IB/VB
#if defined(USE_DX11)
	_RELEASE(hw_VB);
	_RELEASE(hw_IB);
	hw_Geom.destroy();
	_RELEASE(old_VB);
	_RELEASE(old_IB);
	old_Geom.destroy();
#endif
}

#if defined(USE_DX11)
// Blades that fit into the shader's float4 array[], 0 if it does not read one.
static u32 old_array_blades(const ShaderElement* element)
{
	u32 blades = 0;
	if (!element)
		return 0;
	for (u32 n = 0; n < element->passes.size(); ++n)
	{
		const SPass* pass = element->passes[n]._get();
		if (!pass || !pass->constants)
			continue;
		const R_constant* C = pass->constants->get("array");
		if (!C || !C->used || !(C->destination & RC_dest_vertex) || C->vs.cls != RC_1x4)
			continue;
		u32 fits = C->vs.size / sizeof(DetailOldInstance);
		// Written for as many blades, so it must not be the shorter one.
		const R_constant* extra = pass->constants->get("exdata");
		if (fits && extra && (extra->destination & RC_dest_vertex))
			fits = _max(1u, _min(fits, u32(extra->vs.size / sizeof(Fvector4))));
		blades = blades ? _min(blades, fits) : fits;
	}
	return blades;
}

void CDetail::DetectFormat()
{
	old_batch = 0;
	for (u32 lod = 0; lod < 2; ++lod)
	{
		const u32 blades = old_array_blades(shader._get() ? shader->E[lod]._get() : nullptr);
		old_format[lod] = blades != 0;
		if (blades)
			old_batch = _min(old_batch ? old_batch : DetailOldBatch, blades);
	}
}

void CDetail::LoadOldGeometry()
{
	if (!uses_old_format() || !number_vertices || !number_indices)
		return;
	// 16-bit indices
	old_batch = _max(1u, _min(old_batch, 65536u / number_vertices));

	xr_vector<DetailOldVertex> vb;
	xr_vector<u16> ib;
	vb.reserve(old_batch * number_vertices);
	ib.reserve(old_batch * number_indices);
	const float height = bv_bb.max.y - bv_bb.min.y;
	for (u32 blade = 0; blade < old_batch; ++blade)
	{
		for (u32 v = 0; v < number_vertices; ++v)
			vb.push_back(detail_old_vertex(vertices[v].P, vertices[v].u, vertices[v].v, height, blade));
		for (u32 i = 0; i < number_indices; ++i)
			ib.push_back(u16(indices[i] + blade * number_vertices));
	}
	R_CHK(dx10BufferUtils::CreateVertexBuffer(&old_VB, vb.data(), old_batch * number_vertices * sizeof(DetailOldVertex)));
	R_CHK(dx10BufferUtils::CreateIndexBuffer(&old_IB, ib.data(), old_batch * number_indices * sizeof(u16)));
	old_Geom.create(dwDeclOld, old_VB, old_IB);
}
#endif

void CDetail::transfer(Fmatrix& mXform, fvfVertexOut* vDest, u32 C, u16* iDest, u32 iOffset)
{
	// Transfer vertices
	{
		CDetail::fvfVertexIn *srcIt = vertices, *srcEnd = vertices + number_vertices;
		CDetail::fvfVertexOut* dstIt = vDest;
		for (; srcIt != srcEnd; srcIt++, dstIt++)
		{
			mXform.transform_tiny(dstIt->P, srcIt->P);
			dstIt->C = C;
			dstIt->u = srcIt->u;
			dstIt->v = srcIt->v;
		}
	}

	// Transfer indices (in 32bit lines)
	VERIFY(iOffset<65535);
	{
		u32 item = (iOffset << 16) | iOffset;
		u32 count = number_indices / 2;
		LPDWORD sit = LPDWORD(indices);
		LPDWORD send = sit + count;
		LPDWORD dit = LPDWORD(iDest);
		for (; sit != send; dit++, sit++) *dit = *sit + item;
		if (number_indices & 1)
			iDest[number_indices - 1] = u16(indices[number_indices - 1] + u16(iOffset));
	}
}

void CDetail::transfer(Fmatrix& mXform, fvfVertexOut* vDest, u32 C, u16* iDest, u32 iOffset, float du, float dv)
{
	// Transfer vertices
	{
		CDetail::fvfVertexIn *srcIt = vertices, *srcEnd = vertices + number_vertices;
		CDetail::fvfVertexOut* dstIt = vDest;
		for (; srcIt != srcEnd; srcIt++, dstIt++)
		{
			mXform.transform_tiny(dstIt->P, srcIt->P);
			dstIt->C = C;
			dstIt->u = srcIt->u + du;
			dstIt->v = srcIt->v + dv;
		}
	}

	// Transfer indices (in 32bit lines)
	VERIFY(iOffset<65535);
	{
		u32 item = (iOffset << 16) | iOffset;
		u32 count = number_indices / 2;
		LPDWORD sit = LPDWORD(indices);
		LPDWORD send = sit + count;
		LPDWORD dit = LPDWORD(iDest);
		for (; sit != send; dit++, sit++) *dit = *sit + item;
		if (number_indices & 1)
			iDest[number_indices - 1] = u16(indices[number_indices - 1] + u16(iOffset));
	}
}

void CDetail::Load(IReader* S)
{
	// Shader
	string256 fnT, fnS;
	S->r_stringZ(fnS, sizeof(fnS));
	S->r_stringZ(fnT, sizeof(fnT));
	shader.create(fnS, fnT);

	// Params
	m_Flags.assign(S->r_u32());
	m_fMinScale = S->r_float();
	m_fMaxScale = S->r_float();
	number_vertices = S->r_u32();
	number_indices = S->r_u32();
	R_ASSERT(0==(number_indices%3));

	// Vertices                             
	u32 size_vertices = number_vertices * sizeof(fvfVertexIn);
	vertices = xr_alloc<CDetail::fvfVertexIn>(number_vertices);
	S->r(vertices, size_vertices);

	// Indices
	u32 size_indices = number_indices * sizeof(u16);
	indices = xr_alloc<u16>(number_indices);
	S->r(indices, size_indices);

	// Validate indices
#ifdef DEBUG
	for (u32 idx = 0; idx<number_indices; idx++)
		R_ASSERT	(indices[idx]<(u16)number_vertices);
#endif

	// Calc BB & SphereRadius
	bv_bb.invalidate();
	for (u32 i = 0; i < number_vertices; i++)
		bv_bb.modify(vertices[i].P);
	bv_bb.getsphere(bv_sphere.P, bv_sphere.R);

#ifndef _EDITOR
	Optimize();
#endif

	// Upload the optimized vertices and indices.
#if defined(USE_DX11)
	{
		xr_vector<vertHW> pV;
		for (u32 v = 0; v < number_vertices; v++)
		{
			vertHW V;
			V.pos_frac.x = vertices[v].P.x;
			V.pos_frac.y = vertices[v].P.y;
			V.pos_frac.z = vertices[v].P.z;
			V.pos_frac.w = vertices[v].P.y / (bv_bb.max.y - bv_bb.min.y);

			V.uv.x = vertices[v].u;
			V.uv.y = vertices[v].v;
			pV.push_back(V);
		}
		R_CHK(dx10BufferUtils::CreateVertexBuffer(&hw_VB, pV.data(), number_vertices * sizeof(vertHW)));
		R_CHK(dx10BufferUtils::CreateIndexBuffer(&hw_IB, indices, size_indices));
		hw_Geom.create(dwDecl, hw_VB, hw_IB);
	}
	DetectFormat();
	LoadOldGeometry();
#endif

}

#ifndef _EDITOR
#include "xrstripify.h"

void CDetail::Optimize()
{
	xr_vector<u16> vec_indices, vec_permute;
	const int cache = HW.Caps.geometry.dwVertexCache;

	// Stripify
	vec_indices.assign(indices, indices + number_indices);
	vec_permute.resize(number_vertices);
	int vt_old = xrSimulate(vec_indices, cache);
	xrStripify(vec_indices, vec_permute, cache, 0);
	int vt_new = xrSimulate(vec_indices, cache);
	if (vt_new < vt_old)
	{
		// Msg					("* DM: %d verts, %d indices, VT: %d/%d",number_vertices,number_indices,vt_old,vt_new);

		// Copy faces
		CopyMemory(indices, &*vec_indices.begin(), vec_indices.size()*sizeof(u16));

		// Permute vertices
		xr_vector<fvfVertexIn> verts;
		verts.assign(vertices, vertices + number_vertices);
		for (u32 i = 0; i < verts.size(); i++)
			vertices[i] = verts[vec_permute[i]];
	}
}
#endif
