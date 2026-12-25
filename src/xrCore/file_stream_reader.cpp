#include "stdafx.h"
#include "file_stream_reader.h"

void CFileStreamReader::construct(LPCSTR file_name, const u32& window_size)
{
	m_file_handle = CreateFile(file_name, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);

	VERIFY(m_file_handle != INVALID_HANDLE_VALUE);
	// the whole size: level.geom of a large level may have more than 4 GB
	LARGE_INTEGER size;
	size.QuadPart = 0;
	GetFileSizeEx(m_file_handle, &size);
	const u64 file_size = u64(size.QuadPart);

	HANDLE file_mapping_handle = CreateFileMapping(m_file_handle, 0, PAGE_READONLY, 0, 0, 0);
	R_ASSERT(file_mapping_handle != NULL);

	xr_shared_ptr<void> mapping = xr_make_shared_with_deleter(file_mapping_handle, [](void* handle) { CloseHandle(handle); });
	inherited::construct(file_mapping_handle, 0, file_size, file_size, window_size, mapping);
}

void CFileStreamReader::destroy()
{
	inherited::destroy();
	CloseHandle(m_file_handle);
}
