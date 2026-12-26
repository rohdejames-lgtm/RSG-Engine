#pragma once

// A vertex buffer of its own (F_LIT, drawn as quads) that workers write where the video card reads it. It stays mapped
// from map() to unmap(), both on the render thread, while others map the shared stream and draw from it. Only written:
// reading from it is slow. One map() per use, the memory of the use before is thrown away.
class DirectVertices
{
	ID3DVertexBuffer* buffer = nullptr;
	FVF::LIT* mapped = nullptr;
	u32 capacity = 0; // vertices
	ref_geom quads;

public:
	DirectVertices() = default;
	DirectVertices(const DirectVertices&) = delete;
	DirectVertices& operator=(const DirectVertices&) = delete;

	ref_geom& geom() { return quads; }

	// Null: no memory for it, the caller goes through the shared stream
	FVF::LIT* map(u32 vertices)
	{
		VERIFY(!mapped);
		if (capacity < vertices)
		{
			release();
			D3D_BUFFER_DESC desc;
			ZeroMemory(&desc, sizeof(desc));
			const u32 wanted = _max(vertices + vertices / 2, 4096u);
			desc.ByteWidth = wanted * sizeof(FVF::LIT);
			desc.Usage = D3D_USAGE_DYNAMIC;
			desc.BindFlags = D3D_BIND_VERTEX_BUFFER;
			desc.CPUAccessFlags = D3D_CPU_ACCESS_WRITE;
			if (FAILED(HW.pDevice->CreateBuffer(&desc, 0, &buffer)))
			{
				buffer = nullptr;
				return nullptr;
			}
			HW.stats_manager.increment_stats_vb(buffer);
			capacity = wanted;
			quads.create(FVF::F_LIT, buffer, dxRenderDeviceRender::Instance().QuadIB);
		}
		D3D11_MAPPED_SUBRESOURCE resource;
		if (SUCCEEDED(HW.get_context(CHW::IMM_CTX_ID)->Map(buffer, 0, D3D_MAP_WRITE_DISCARD, 0, &resource)))
			mapped = (FVF::LIT*)resource.pData;
		return mapped;
	}

	void unmap()
	{
		if (!mapped)
			return;
		HW.get_context(CHW::IMM_CTX_ID)->Unmap(buffer, 0);
		mapped = nullptr;
	}

	void release()
	{
		unmap();
		quads.destroy();
		capacity = 0;
		if (!buffer)
			return;
		HW.stats_manager.decrement_stats_vb(buffer);
		_RELEASE(buffer);
	}
};
