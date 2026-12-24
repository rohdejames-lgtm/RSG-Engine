#pragma once

#include "IRenderDetailModel.h"

class ECORE_API CDetail : public IRender_DetailModel
{
public:

#if defined(USE_DX11)
    ref_geom hw_Geom;
    ID3DVertexBuffer* hw_VB;
    ID3DIndexBuffer* hw_IB;

	// For vertex shaders that read blades from constants (DetailInstances.h): the same
	// model old_batch times in one buffer. Empty if both variants take instances.
	ref_geom old_Geom;
	ID3DVertexBuffer* old_VB = nullptr;
	ID3DIndexBuffer* old_IB = nullptr;
	u32 old_batch = 0;
	bool old_format[2] = {}; // by shader element: 0 = waving, 1 = still

	bool uses_old_format() const { return old_format[0] || old_format[1]; }
	void DetectFormat();
	void LoadOldGeometry();
#endif

	void Load(IReader* S);
	void Optimize();
	virtual void Unload();

	virtual void transfer(Fmatrix& mXform, fvfVertexOut* vDest, u32 C, u16* iDest, u32 iOffset);
	virtual void transfer(Fmatrix& mXform, fvfVertexOut* vDest, u32 C, u16* iDest, u32 iOffset, float du, float dv);
	virtual ~CDetail();
};
