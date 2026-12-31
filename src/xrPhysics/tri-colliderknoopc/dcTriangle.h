#pragma		once
struct Triangle
{
	//dReal* v0;
	//dReal* v1;
	//dReal* v2;
	dVector3 side0;
	dVector3 side1;
	dVector3 norm;
	dReal dist;
	dReal pos;
	dReal depth;
	const CDB::StaticTri* T; // valid during one collision

	Triangle()
	{
		T = NULL;
#ifdef DEBUG
		depth	=-dInfinity;
		dist	=-dInfinity;
#endif
	}
};
