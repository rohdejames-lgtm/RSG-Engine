#include "stdafx.h"
#pragma hdrstop

#include "../xrRender/R_Backend.h"

R_constants::R_constants(CBackend& cmd_list_in)
	: cmd_list(cmd_list_in)
{
}

dx10ConstantBuffer& R_constants::GetCBuffer(R_constant* C, BufferType BType)
{
	if (BType == BT_PixelBuffer)
	{
		//	Decode index
		int iBufferIndex = (C->destination & RC_dest_pixel_cb_index_mask) >> RC_dest_pixel_cb_index_shift;

		VERIFY(iBufferIndex<CBackend::MaxCBuffers);
		VERIFY(cmd_list.m_aPixelConstants[iBufferIndex]);
		return *cmd_list.m_aPixelConstants[iBufferIndex];
	}
	else if (BType == BT_VertexBuffer)
	{
		//	Decode index
		int iBufferIndex = (C->destination & RC_dest_vertex_cb_index_mask) >> RC_dest_vertex_cb_index_shift;

		VERIFY(iBufferIndex<CBackend::MaxCBuffers);
		VERIFY(cmd_list.m_aVertexConstants[iBufferIndex]);
		return *cmd_list.m_aVertexConstants[iBufferIndex];
	}
	else if (BType == BT_GeometryBuffer)
	{
		//	Decode index
		int iBufferIndex = (C->destination & RC_dest_geometry_cb_index_mask) >> RC_dest_geometry_cb_index_shift;

		VERIFY(iBufferIndex<CBackend::MaxCBuffers);
		VERIFY(cmd_list.m_aGeometryConstants[iBufferIndex]);
		return *cmd_list.m_aGeometryConstants[iBufferIndex];
	}
#ifdef USE_DX11
	else if (BType == BT_HullBuffer)
	{
		//	Decode index
		int iBufferIndex = (C->destination & RC_dest_hull_cb_index_mask) >> RC_dest_hull_cb_index_shift;

		VERIFY(iBufferIndex<CBackend::MaxCBuffers);
		VERIFY(cmd_list.m_aHullConstants[iBufferIndex]);
		return *cmd_list.m_aHullConstants[iBufferIndex];
	}
	else if (BType == BT_DomainBuffer)
	{
		//	Decode index
		int iBufferIndex = (C->destination & RC_dest_domain_cb_index_mask) >> RC_dest_domain_cb_index_shift;

		VERIFY(iBufferIndex<CBackend::MaxCBuffers);
		VERIFY(cmd_list.m_aDomainConstants[iBufferIndex]);
		return *cmd_list.m_aDomainConstants[iBufferIndex];
	}
	else if (BType == BT_Compute)
	{
		//	Decode index
		int iBufferIndex = (C->destination & RC_dest_compute_cb_index_mask) >> RC_dest_compute_cb_index_shift;

		VERIFY(iBufferIndex<CBackend::MaxCBuffers);
		VERIFY(cmd_list.m_aComputeConstants[iBufferIndex]);
		return *cmd_list.m_aComputeConstants[iBufferIndex];
	}
#endif

	FATAL("Unreachable code");
	//Just hack to avoid warning;
	dx10ConstantBuffer* ptr = 0;
	return *ptr;
}

void R_constants::flush_cache()
{
	const auto sent = [this](u32 bytes)
	{
#ifdef USE_DX11
		cmd_list.stat.constant_maps += bytes != 0;
		cmd_list.stat.constant_bytes += bytes;
#endif
	};
#ifdef USE_DX11
	if (ps_r2_fast_constants)
	{
		ref_cbuffer* const bound[] = {nullptr, cmd_list.m_aPixelConstants, cmd_list.m_aVertexConstants, cmd_list.m_aGeometryConstants,
			cmd_list.m_aHullConstants, cmd_list.m_aDomainConstants, cmd_list.m_aComputeConstants};
		for (u32 type = 1; type < sizeof(bound) / sizeof(bound[0]); ++type)
			for (u32 slot = 0, slots = cmd_list.m_cbuffers_used[type]; slots; ++slot, slots >>= 1)
				if ((slots & 1) && bound[type][slot])
					sent(bound[type][slot]->Flush(cmd_list.context_id));
		return;
	}
#endif
	for (int i = 0; i < CBackend::MaxCBuffers; ++i)
	{
		if (cmd_list.m_aVertexConstants[i])
			sent(cmd_list.m_aVertexConstants[i]->Flush(cmd_list.context_id));

		if (cmd_list.m_aPixelConstants[i])
			sent(cmd_list.m_aPixelConstants[i]->Flush(cmd_list.context_id));

		if (cmd_list.m_aGeometryConstants[i])
			sent(cmd_list.m_aGeometryConstants[i]->Flush(cmd_list.context_id));

#ifdef USE_DX11
		if (cmd_list.m_aHullConstants[i])
			sent(cmd_list.m_aHullConstants[i]->Flush(cmd_list.context_id));

		if (cmd_list.m_aDomainConstants[i])
			sent(cmd_list.m_aDomainConstants[i]->Flush(cmd_list.context_id));

		if (cmd_list.m_aComputeConstants[i])
			sent(cmd_list.m_aComputeConstants[i]->Flush(cmd_list.context_id));
#endif
	}
}
