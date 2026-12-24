// Stand-ins for a skinned model, once in namespace before and once in namespace now. The functions that make marks
// are the engine's own, cut out by run.sh.
struct CKinematics;
struct CSkeletonWallmark
{
	struct WMFace
	{
		Fvector3 vert[3];
		Fvector2 uv[3];
		u16 bone_id[3][4];
		float weight[3][3];
	};
	CKinematics* parent;
	const Fmatrix* xform;
	ref_shader shader;
	Fvector3 contact;
	float start, end;
	Fsphere m_LocalBounds, m_Bounds;
	std::vector<WMFace> m_Faces;

	CSkeletonWallmark(CKinematics* p, const Fmatrix* m, ref_shader s, const Fvector& cp, float ts, float te)
		: parent(p), xform(m), shader(s), contact(cp), start(ts), end(te) {}
	bool Similar(ref_shader& sh, const Fvector& cp, float eps) { return shader == sh && contact.similar(cp, eps); }
	const Fmatrix* XFORM() { return xform; }
	const Fvector3& ContactPoint() { return contact; }
	ref_shader Shader() { return shader; }
};

struct CSkeletonX
{
	CKinematics* Parent;
	u16 child;
	ref_smem<vertBoned1W> Vertices1W;
	ref_smem<vertBoned2W> Vertices2W;
	ref_smem<vertBoned3W> Vertices3W;
	ref_smem<vertBoned4W> Vertices4W;
	std::vector<u16> indices;

	BOOL PickBone(IKinematics::pick_result& r, float dist, const Fvector& S, const Fvector& D, u16 bone);
	void FillVertices(const Fmatrix& view, CSkeletonWallmark& wm, const Fvector& normal, float size, u16 bone);
#define FILL(n) void _FillVerticesSoft##n##W(const Fmatrix&, CSkeletonWallmark&, const Fvector&, float, u16*, CBoneData::FacesVec&);
	FILL(1) FILL(2) FILL(3) FILL(4)
#undef FILL
};

struct CKinematics
{
	std::vector<CBoneData> bones;
	std::vector<CBoneInstance> instances;
	std::vector<CSkeletonX*> children;
	std::vector<intrusive_ptr<CSkeletonWallmark>> wallmarks;

	u16 LL_BoneCount() const { return u16(bones.size()); }
	CBoneData& LL_GetData(u16 i) { return bones[i]; }
	CBoneInstance& LL_GetBoneInstance(u16 i) { return instances[i]; }
	BOOL LL_GetBoneVisible(u16 i) { return bones[i].visible; }
	CSkeletonX* LL_GetChild(u32 i) { return children[i]; }
	void AddWallmark(const Fmatrix* parent, const Fvector3& start, const Fvector3& dir, ref_shader shader, float size, float ttl = 0.f);
	void ClearWallmarks();
#ifdef NOW
	static void begin_wallmark_batch();
	static void end_wallmark_batch();
	intrusive_ptr<CSkeletonWallmark> BuildWallmark(const Fmatrix* parent, const Fvector3& start, const Fvector3& dir,
	                                               const ref_shader& shader, float size, float ttl, const float* angle);
	void KeepWallmark(const intrusive_ptr<CSkeletonWallmark>& mark);
	struct wallmark_job;
	struct wallmark_batch;
#endif
};
