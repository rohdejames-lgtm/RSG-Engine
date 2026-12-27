#ifndef STREAM_READER_INLINE_H
#define STREAM_READER_INLINE_H

IC CStreamReader::CStreamReader()
{
}

IC CStreamReader::CStreamReader(const CStreamReader& object) :
	m_start_offset(object.m_start_offset),
	m_file_size(object.m_file_size),
	m_archive_size(object.m_archive_size),
	m_window_size(object.m_window_size)
{
	// should be never called
}

IC CStreamReader& CStreamReader::operator=(const CStreamReader&)
{
	// should be never called
	return (*this);
}

IC const HANDLE& CStreamReader::file_mapping_handle() const
{
	return (m_file_mapping_handle);
}

IC void CStreamReader::unmap()
{
	UnmapViewOfFile(m_current_map_view_of_file);
}

IC void CStreamReader::remap(const u64& new_offset)
{
	unmap();
	map(new_offset);
}

IC u64 CStreamReader::elapsed64() const
{
	u64 offset_from_file_start = tell64();
	VERIFY(m_file_size >= offset_from_file_start);
	return (m_file_size - offset_from_file_start);
}

IC u32 CStreamReader::elapsed() const
{
	const u64 result = elapsed64();
	return ((result > u64(0xffffffff)) ? u32(0xffffffff) : u32(result));
}

IC u64 CStreamReader::length64() const
{
	return (m_file_size);
}

IC u32 CStreamReader::length() const
{
	return ((m_file_size > u64(0xffffffff)) ? u32(0xffffffff) : u32(m_file_size));
}

IC void CStreamReader::seek(const int& offset)
{
	// In 64 bits: with more than 2 GB between here and there the 32 bit difference changed its sign, so rewind()
	// near the end of such a level.geom went forward, past the end of the file, and the level did not load.
	// The offset is a position from the start of the file, never negative: callers pass u32.
	seek64(u64(u32(offset)));
}

IC u64 CStreamReader::tell64() const
{
	VERIFY(m_current_pointer >= m_start_pointer);
	VERIFY(u32(m_current_pointer - m_start_pointer) <= m_current_window_size);
	return (m_current_offset_from_start + u64(m_current_pointer - m_start_pointer));
}

IC u32 CStreamReader::tell() const
{
	return (u32(tell64()));
}

IC void CStreamReader::seek64(const u64& offset)
{
	advance64(s64(offset) - s64(tell64()));
}

IC void CStreamReader::close()
{
	destroy();
	CStreamReader* self = this;
	xr_delete(self);
}

#endif // STREAM_READER_INLINE_H
