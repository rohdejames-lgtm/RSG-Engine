BOOL CSkeletonX::PickBone(IKinematics::pick_result& r, float dist, const Fvector& S, const Fvector& D, u16 bone)
{
	CBoneData::FacesVec& faces = Parent->LL_GetData(bone).child_faces[child];
	if (*Vertices1W) return pick_bone<vertBoned1W>(Vertices1W, Parent, r, dist, S, D, &indices[0], faces);
	if (*Vertices2W) return pick_bone<vertBoned2W>(Vertices2W, Parent, r, dist, S, D, &indices[0], faces);
	if (*Vertices3W) return pick_bone<vertBoned3W>(Vertices3W, Parent, r, dist, S, D, &indices[0], faces);
	return pick_bone<vertBoned4W>(Vertices4W, Parent, r, dist, S, D, &indices[0], faces);
}

void CSkeletonX::FillVertices(const Fmatrix& view, CSkeletonWallmark& wm, const Fvector& normal, float size, u16 bone)
{
	CBoneData::FacesVec& faces = Parent->LL_GetData(bone).child_faces[child];
	if (*Vertices1W) _FillVerticesSoft1W(view, wm, normal, size, &indices[0], faces);
	else if (*Vertices2W) _FillVerticesSoft2W(view, wm, normal, size, &indices[0], faces);
	else if (*Vertices3W) _FillVerticesSoft3W(view, wm, normal, size, &indices[0], faces);
	else _FillVerticesSoft4W(view, wm, normal, size, &indices[0], faces);
}
