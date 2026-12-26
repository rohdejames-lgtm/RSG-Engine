#ifndef	dx10ConstantBuffer_impl_included
#define	dx10ConstantBuffer_impl_included
#pragma once

IC Fvector4* dx10ConstantBuffer::Access(u16 offset)
{
	//	TODO: DX10: Implement code which will check if set actually changes code.
	m_bChanged = true;

	//	Check buffer size in client code: don't know if actual data will cross
	//	buffer boundaries.
	VERIFY(offset<(int)m_uiBufferSize);
	BYTE* res = ((BYTE*)m_pBufferData) + offset;
	return (Fvector4*)res;
}

IC void dx10ConstantBuffer::set(R_constant* C, R_constant_load& L, const Fmatrix& A)
{
	VERIFY(RC_float == C->type);
	//	TEST
	//return;

	//Fvector4*	it	= c_f.access	(L.index);
	Fvector4* it = Access(L.index);
	switch (L.cls)
	{
	case RC_2x4:
		//c_f.dirty			(L.index,L.index+2);
		VERIFY(u32((u32)L.index+2*lineSize) <= m_uiBufferSize);
		it[0].set(A._11, A._21, A._31, A._41);
		it[1].set(A._12, A._22, A._32, A._42);
		break;
	case RC_3x4:
		//c_f.dirty			(L.index,L.index+3);
		VERIFY(u32((u32)L.index+3*lineSize) <= m_uiBufferSize);
		it[0].set(A._11, A._21, A._31, A._41);
		it[1].set(A._12, A._22, A._32, A._42);
		it[2].set(A._13, A._23, A._33, A._43);
		break;
	case RC_4x4:
		//c_f.dirty			(L.index,L.index+4);
		VERIFY(u32((u32)L.index+4*lineSize) <= m_uiBufferSize);
		it[0].set(A._11, A._21, A._31, A._41);
		it[1].set(A._12, A._22, A._32, A._42);
		it[2].set(A._13, A._23, A._33, A._43);
		it[3].set(A._14, A._24, A._34, A._44);
		break;
	default:
#ifdef DEBUG
		Debug.fatal		(DEBUG_INFO,"Invalid constant run-time-type for '%s'",*C->name);
#else
		NODEFAULT;
#endif
	}
}

IC void dx10ConstantBuffer::set(R_constant* C, R_constant_load& L, const Fvector4& A)
{
	VERIFY(RC_float == C->type);
	VERIFY(RC_1x4 == L.cls || RC_1x3 == L.cls || RC_1x2 == L.cls || RC_1x1 == L.cls);
	//Fvector4*	it	= Access(L.index);
	//it->set	(A);

	float* it = (float*)Access(L.index);

	size_t count = 4;
	switch (L.cls)
	{
	case RC_1x1:
		count = 1;
		break;
	case RC_1x2:
		count = 2;
		break;
	case RC_1x3:
		count = 3;
		break;
	case RC_1x4:
		count = 4;
		break;
	default:
		break;
	}

	VERIFY(u32((u32)L.index+count*sizeof(float)) <= m_uiBufferSize);
	CopyMemory(it, &A[0], count*sizeof(float));

	//c_f.access	(L.index)->set	(A);
	//c_f.dirty	(L.index,L.index+1);
}

IC void dx10ConstantBuffer::set(R_constant* C, R_constant_load& L, float A)
{
	VERIFY(RC_float == C->type);
	VERIFY(RC_1x1 == L.cls);
	float* it = (float*)Access(L.index);
	VERIFY(u32((u32)L.index+sizeof(float)) <= m_uiBufferSize);
	*it = A;

	//c_f.access	(L.index)->set	(A);
	//c_f.dirty	(L.index,L.index+1);
}

IC void dx10ConstantBuffer::set(R_constant* C, R_constant_load& L, int A)
{
	VERIFY(RC_int == C->type);
	VERIFY(RC_1x1 == L.cls);
	int* it = (int*)Access(L.index);
	VERIFY(u32((u32)L.index+sizeof(int)) <= m_uiBufferSize);
	*it = A;

	//c_f.access	(L.index)->set	(A);
	//c_f.dirty	(L.index,L.index+1);
}

IC void dx10ConstantBuffer::seta(R_constant* C, R_constant_load& L, u32 e, const Fmatrix& A)
{
	//	TEST
	//return;
	VERIFY(RC_float == C->type);
	m_uiUnusedCount = 0;
	u32 base;
	Fvector4* it;
	switch (L.cls)
	{
	case RC_2x4:
		//base				= L.index + 2*e;
		//it					= c_f.access	(base);
		//c_f.dirty			(base,base+2);
		base = (u32)L.index + 2 * lineSize * e;
		it = Access((u16)base);
		VERIFY((base+2*lineSize) <= m_uiBufferSize);
		it[0].set(A._11, A._21, A._31, A._41);
		it[1].set(A._12, A._22, A._32, A._42);
		break;
	case RC_3x4:
		//base				= L.index + 3*e;
		//it					= c_f.access	(base);
		//c_f.dirty			(base,base+3);
		base = (u32)L.index + 3 * lineSize * e;
		it = Access((u16)base);
		VERIFY((base+3*lineSize) <= m_uiBufferSize);
		it[0].set(A._11, A._21, A._31, A._41);
		it[1].set(A._12, A._22, A._32, A._42);
		it[2].set(A._13, A._23, A._33, A._43);
		break;
	case RC_4x4:
		//base				= L.index + 4*e;
		//it					= c_f.access	(base);
		//c_f.dirty			(base,base+4);
		base = (u32)L.index + 4 * lineSize * e;
		it = Access((u16)base);
		VERIFY((base+4*lineSize) <= m_uiBufferSize);
		it[0].set(A._11, A._21, A._31, A._41);
		it[1].set(A._12, A._22, A._32, A._42);
		it[2].set(A._13, A._23, A._33, A._43);
		it[3].set(A._14, A._24, A._34, A._44);
		break;
	default:
#ifdef DEBUG
		Debug.fatal		(DEBUG_INFO,"Invalid constant run-time-type for '%s'",*C->name);
#else
		NODEFAULT;
#endif
	}
}

IC void dx10ConstantBuffer::seta(R_constant* C, R_constant_load& L, u32 e, const Fvector4& A)
{
	//	TEST
	//return;
	VERIFY(RC_float == C->type);
	VERIFY(RC_1x4 == L.cls || RC_1x3 == L.cls || RC_1x2 == L.cls);

	m_uiUnusedCount = 0;
	static const u16 lineSize = 4 * sizeof(float);
	u32 base = (u32)L.index + lineSize * e;
	Fvector4* it = Access((u16)base);
	VERIFY((base+lineSize) <= m_uiBufferSize);
	it->set(A);

	//u32			base	= L.index + e;
	//c_f.access	(base)->set	(A);
	//c_f.dirty	(base,base+1);
}

IC void dx10ConstantBuffer::seta_rows(R_constant* C, R_constant_load& L, const Fvector4* rows, u32 count, bool rest_unused)
{
	if (!count)
		return;
	VERIFY(RC_float == C->type);
	VERIFY(RC_1x4 == L.cls || RC_1x3 == L.cls || RC_1x2 == L.cls);
	VERIFY((u32)L.index + count * lineSize <= m_uiBufferSize);
	CopyMemory(Access(L.index), rows, count * lineSize);

	const u32 begin = (u32)L.index + count * lineSize;
	const u32 end = (u32)L.index + L.size;
	// What was said about this array before no longer holds
	for (u32 i = 0; i < m_uiUnusedCount;)
	{
		if (m_Unused[i].end == end)
			m_Unused[i] = m_Unused[--m_uiUnusedCount];
		else
			++i;
	}
	if (rest_unused && begin < end && end <= m_uiBufferSize && m_uiUnusedCount < MaxUnusedParts)
		m_Unused[m_uiUnusedCount++] = {begin, end};
}

// Everything but the unused parts. Returns the bytes copied
IC u32 dx10ConstantBuffer::CopyUsed(BYTE* to)
{
	const BYTE* from = (const BYTE*)m_pBufferData;
	if (m_uiUnusedCount == 2 && m_Unused[1].begin < m_Unused[0].begin)
	{
		const UnusedPart first = m_Unused[1];
		m_Unused[1] = m_Unused[0];
		m_Unused[0] = first;
	}
	u32 at = 0;
	u32 copied = 0;
	for (u32 i = 0; i < m_uiUnusedCount; ++i)
	{
		CopyMemory(to + at, from + at, m_Unused[i].begin - at);
		copied += m_Unused[i].begin - at;
		at = m_Unused[i].end;
	}
	CopyMemory(to + at, from + at, m_uiBufferSize - at);
	copied += m_uiBufferSize - at;
	m_bPartSent = m_uiUnusedCount != 0;
	m_uiUnusedCount = 0;
	return copied;
}

IC void dx10ConstantBuffer::set_bytes(R_constant_load& L, const void* data, u32 bytes)
{
	VERIFY((u32)L.index + L.size <= m_uiBufferSize);
	m_uiUnusedCount = 0;
	BYTE* it = (BYTE*)Access(L.index);
	const u32 copied = _min(bytes, L.size);
	CopyMemory(it, data, copied);
	ZeroMemory(it + copied, L.size - copied);
}

IC void* dx10ConstantBuffer::AccessDirect(R_constant_load& L, u32 DataSize)
{
	//	Check buffer size in client code: don't know if actual data will cross
	//	buffer boundaries.
	VERIFY(L.index<(int)m_uiBufferSize);
	BYTE* res = ((BYTE*)m_pBufferData) + L.index;

	if ((u32)L.index + DataSize <= m_uiBufferSize)
	{
		m_bChanged = true;
		m_uiUnusedCount = 0;
		return res;
	}
	else return 0;
}

#endif	//	dx10ConstantBuffer_impl_included
