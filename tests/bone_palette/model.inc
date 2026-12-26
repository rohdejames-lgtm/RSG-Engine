class dx10ConstantBuffer
{
public:
	void* m_pBufferData; u32 m_uiBufferSize; bool m_bChanged; static const u32 lineSize = sizeof(Fvector4);
	Fvector4* Access(u16 offset);
	void set(R_constant* C, R_constant_load& L, const Fmatrix& A); void set(R_constant* C, R_constant_load& L, const Fvector4& A);
	void set(R_constant* C, R_constant_load& L, float A); void set(R_constant* C, R_constant_load& L, int A);
	void seta(R_constant* C, R_constant_load& L, u32 e, const Fmatrix& A); void seta(R_constant* C, R_constant_load& L, u32 e, const Fvector4& A);
	void seta_rows(R_constant* C, R_constant_load& L, const Fvector4* rows, u32 count, bool rest_unused = false);
	struct UnusedPart { u32 begin, end; }; static const u32 MaxUnusedParts = 2; UnusedPart m_Unused[MaxUnusedParts]; u32 m_uiUnusedCount = 0; bool m_bPartSent = false;
	u32 CopyUsed(BYTE* to);
	void set_bytes(R_constant_load& L, const void* data, u32 bytes); void* AccessDirect(R_constant_load& L, u32 DataSize);
};

// One shader's constants in one buffer, as skin.h has them: matrices, then both bone arrays
struct Table
{
	std::vector<R_constant> all; std::vector<u8> memory; dx10ConstantBuffer buffer;
	Table(bool prev, bool base, u32 lead)
	{
		u16 at = u16(lead * 16);
		auto add = [&](LPCSTR n, u16 cls, u32 size) { R_constant c; c.name = n; c.vs = {at, cls, size}; all.push_back(c); at = u16(at + size); };
		add("m_wvp_prev", RC_4x4, 64); add("sbones_array", RC_1x4, 234 * 16); if (prev) add("sbones_array_prev", RC_1x4, 234 * 16); if (base) add("s_base", RC_1x4, 16);
		memory.assign(at, 0); buffer.m_pBufferData = memory.data(); buffer.m_uiBufferSize = at; buffer.m_bChanged = false;
	}
	R_constant* get(const shared_str& n) { ++lookups; for (R_constant& c : all) if (c.name == n) return &c; return nullptr; }
	static inline u64 lookups = 0;
};

class CBackend
{
public:
	Table* ctable = nullptr; std::vector<Draw>* log = nullptr; int geom = 0;
	struct { Fmatrix m_w, m_v_prev, m_p_prev; void unmap() {} } xforms;
	struct { Statistic r; } stat;
	R_constant* get_c(shared_str& n) { return ctable ? ctable->get(n) : nullptr; }
	void set_c(R_constant* C, const Fmatrix& A) { if (C) ctable->buffer.set(C, C->vs, A); }
	void set_c(LPCSTR n, const Fmatrix& A) { shared_str s(n); set_c(get_c(s), A); }
	void set_ca(R_constant* C, u32 e, float x, float y, float z, float w) { if (C) { Fvector4 d; d.set(x, y, z, w); ctable->buffer.seta(C, C->vs, e, d); } }
#ifdef NOW
	// What the driver gets: garbage where the engine says that nothing is read, the same bytes everywhere else
	void flush()
	{
		dx10ConstantBuffer& b = ctable->buffer; if (!b.m_bChanged && !b.m_bPartSent) return;
		std::vector<u8> sent(b.m_uiBufferSize, 0xCD), expected = ctable->memory; u32 bytes = b.m_uiBufferSize;
		for (u32 i = 0; i < b.m_uiUnusedCount; ++i) { const auto& part = b.m_Unused[i]; std::fill(expected.begin() + part.begin, expected.begin() + part.end, 0xCD); bytes -= part.end - part.begin; }
		CHECK(b.CopyUsed(sent.data()) == bytes); CHECK(sent == expected); b.m_bChanged = false;
	}
	void set_ca_rows(R_constant* C, const Fvector4* rows, u32 count, bool rest_unused = false) { if (C) ctable->buffer.seta_rows(C, C->vs, rows, count, rest_unused); }
	struct SkinnedConstants { R_constant *wvp_prev, *bones, *bones_prev; };
	const SkinnedConstants& skinned_constants(); R_constant* base_texture_constant();
	SkinnedConstants m_skinned_constants; R_constant* m_base_texture_constant; bool m_skinned_known = false, m_base_texture_known = false;
	struct { void unmap() {} } hemi, bus_object, tree, LOD; struct { void UnmapConstants() {} } StateManager;
#include "set_constants.inc"
	void bind(Table* t) { set_Constants(t); }
#else
	void bind(Table* t) { ctable = t; }
	void flush() {}
#endif
	void set_Geometry(ref_geom& g) { geom = g; }
	void set_xform_world(const Fmatrix& M) { xforms.m_w = M; }
	void Render(int, u32, u32, u32 v, u32 first, u32 count) { flush(); if (log) log->push_back({ctable->memory, xforms.m_w, geom, first, count}); }
};

struct CBoneInstance
{
	Fmatrix mTransform, mTransformHidden, mRenderTransform;
#ifndef NOW
	Fmatrix mRenderTransform_prev, mRenderTransform_temp;
#endif
	u8 rest[40];
};

class CKinematics
{
public:
	xrCriticalSection UCalc_Mutex; u32 CurrentFrame = 0; Fmatrix Matrix_Prev, Matrix_Temp; CBoneInstance* bone_instances; u16 count;
	CKinematics(u16 n) : count(n) { bone_instances = new CBoneInstance[n]; Matrix_Temp.identity(); }
	~CKinematics() { delete[] bone_instances; }
	u16 LL_BoneCount() const { return count; }
	CBoneInstance& LL_GetBoneInstance(u16 b) { return bone_instances[b]; }
	Fmatrix& LL_GetTransform_R(u16 b) { return bone_instances[b].mRenderTransform; }
#ifdef NOW
	BonePalette palette; xr_atomic_u32 pose_number{1};
	void pose_changed() { pose_number.store(pose_number.load(std::memory_order_relaxed) + 1, std::memory_order_release); }
#else
	void pose_changed() {}
#endif
};

class CSkeletonX
{
public:
	enum { RM_SKINNING_SOFT, RM_SINGLE, RM_SKINNING_1B, RM_SKINNING_2B, RM_SKINNING_3B, RM_SKINNING_4B };
	CKinematics* Parent; u16 RenderMode; union { u32 RMS_boneid; u32 RMS_bonecount; };
	void _Render_soft(CBackend& c, ref_geom& g, u32 v, u32 i, u32 p) { c.set_Geometry(g); c.Render(0, 0, 0, v, i, p); }
	void _Render(CBackend& cmd_list, ref_geom& hGeom, u32 vCount, u32 iOffset, u32 pCount, u32 phase);
};
