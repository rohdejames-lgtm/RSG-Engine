#pragma once
#include <xmmintrin.h>

// The bone matrices of one skeleton as the shaders take them: three rows of four floats per bone, side by side.
// A body is drawn in several parts and in several passes; the rows are put together once and copied for each of them.
// Not locked: CSkeletonX::_Render uses it under the skeleton's UCalc_Mutex.
class BonePalette
{
	typedef xr_vector<Fvector4> Rows;
	Rows saved; // at the first draw of this frame
	Rows before; // at the first draw of the frame it was drawn in before this one
	Rows changed; // the bones moved after the first draw
	u32 saved_pose = 0;
	u32 changed_pose = 0;

	template <typename Bone>
	static void pack(Rows& rows, const Bone* bones, u32 count)
	{
		rows.resize(count * 3);
		for (u32 bone = 0; bone < count; ++bone)
			write(bones[bone].mRenderTransform, rows.data() + bone * 3);
	}

public:
	// (_11, _21, _31, _41), (_12, _22, _32, _42), (_13, _23, _33, _43)
	static void write(const Fmatrix& M, Fvector4* rows)
	{
		__m128 r0 = _mm_loadu_ps(&M._11);
		__m128 r1 = _mm_loadu_ps(&M._21);
		__m128 r2 = _mm_loadu_ps(&M._31);
		__m128 r3 = _mm_loadu_ps(&M._41);
		_MM_TRANSPOSE4_PS(r0, r1, r2, r3);
		_mm_storeu_ps(&rows[0].x, r0);
		_mm_storeu_ps(&rows[1].x, r1);
		_mm_storeu_ps(&rows[2].x, r2);
	}

	// The part of the matrix that mul_43 reads
	static void read(const Fvector4* rows, Fmatrix& M)
	{
		M.i.set(rows[0].x, rows[1].x, rows[2].x);
		M.j.set(rows[0].y, rows[1].y, rows[2].y);
		M.k.set(rows[0].z, rows[1].z, rows[2].z);
		M.c.set(rows[0].w, rows[1].w, rows[2].w);
		M._14_ = M._24_ = M._34_ = 0.f;
		M._44_ = 1.f;
	}

	// First draw of a frame. pose: a number that changes with the matrices
	template <typename Bone>
	void next_frame(const Bone* bones, u32 count, u32 pose)
	{
		before.swap(saved);
		pack(saved, bones, count);
		saved_pose = pose;
		if (before.size() != saved.size())
			before = saved; // never drawn: it has not moved
	}

	// The model gets another body: the next draw is its first
	void forget()
	{
		saved.clear();
		before.clear();
		saved_pose = 0;
	}

	const Fvector4* previous() const { return before.data(); }

	template <typename Bone>
	const Fvector4* current(const Bone* bones, u32 count, u32 pose)
	{
		if ((saved_pose == pose) && (saved.size() == count * 3))
			return saved.data();
		if ((changed_pose != pose) || (changed.size() != count * 3))
		{
			pack(changed, bones, count);
			changed_pose = pose;
		}
		return changed.data();
	}
};
