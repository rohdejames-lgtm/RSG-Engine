// A stand-in for CFrustum and Fobb: the walk through the tree is the engine's, the test of one box is this
#pragma once
enum EFC_Visible { fcvNone = 0, fcvPartial, fcvFully };
struct sPoly { Fvector v[3]; int n = 0; void resize(int k) { n = k; } Fvector* begin() { return v; } };
class CFrustum
{
public:
	struct plane { Fvector n; float d; } planes[6]; int p_count = 0;
	u32 getMask() const { return (1u << p_count) - 1; }
	EFC_Visible testAABB(const float* mm, u32& mask) const
	{
		for (int i = 0; i < p_count; ++i) if (mask & (1u << i))
		{
			const plane& P = planes[i]; float least = P.d, most = P.d;
			for (int a = 0; a < 3; ++a) { const float x = P.n[a] * mm[a], y = P.n[a] * mm[a + 3]; least += _min(x, y); most += _max(x, y); }
			if (least > 0) return fcvNone;
			if (most <= 0) mask &= ~(1u << i);
		}
		return mask ? fcvPartial : fcvFully;
	}
	bool ClipPoly(sPoly& s, sPoly&) const
	{
		for (int i = 0; i < p_count; ++i) { bool in = false; for (const Fvector& v : s.v) in |= planes[i].n.dotproduct(v) + planes[i].d <= 0; if (!in) return false; }
		return true;
	}
};
struct Fobb
{
	Fvector c; float r; // a ball
	bool ball(const Fvector& lo, const Fvector& hi) const { float d = 0; for (int a = 0; a < 3; ++a) { const float x = _max(0.f, _max(lo[a] - c[a], c[a] - hi[a])); d += x * x; } return d <= r * r; }
	bool intersectAABB(const Fvector& C, const Fvector& E) const { Fvector lo, hi; lo.sub(C, E); hi.add(C, E); return ball(lo, hi); }
	bool intersectTri(const Fvector* v, bool) const { Fvector lo = v[0], hi = v[0]; for (int i = 1; i < 3; ++i) for (int a = 0; a < 3; ++a) { lo[a] = _min(lo[a], v[i][a]); hi[a] = _max(hi[a], v[i][a]); } return ball(lo, hi); }
};
