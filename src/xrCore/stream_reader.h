#ifndef STREAM_READER_H
#define STREAM_READER_H

class XRCORE_API CStreamReader : public IReaderBase<CStreamReader>
{
private:
	HANDLE m_file_mapping_handle;
	xr_shared_ptr<void> m_mapping_owner;
	// 64 bit: level.geom of a large level may have more than 4 GB. The window stays 32 bit.
	u64 m_start_offset;
	u64 m_file_size;
	u64 m_archive_size;
	u32 m_window_size;

private:
	u64 m_current_offset_from_start;
	u32 m_current_window_size;
	u8* m_current_map_view_of_file;
	u8* m_start_pointer;
	u8* m_current_pointer;

private:
	void map(const u64& new_offset);
	IC void unmap();
	IC void remap(const u64& new_offset);

private:
	// should not be called
	IC CStreamReader(const CStreamReader& object);
	IC CStreamReader& operator=(const CStreamReader&);

public:
	IC CStreamReader();

public:
	virtual void construct(
		const HANDLE& file_mapping_handle,
		const u64& start_offset,
		const u64& file_size,
		const u64& archive_size,
		const u32& window_size,
		const xr_shared_ptr<void>& mapping_owner = {}
	);
	virtual void destroy();

public:
	IC const HANDLE& file_mapping_handle() const;
	// The u32 forms give the same values as before up to 4 GB; elapsed() and length() stop at the largest u32
	// beyond. Code that reads large files uses the forms with 64.
	IC u32 elapsed() const;
	IC u32 length() const;
	IC void seek(const int& offset);
	IC u32 tell() const;
	IC u64 elapsed64() const;
	IC u64 length64() const;
	IC u64 tell64() const;
	IC void seek64(const u64& offset);
	IC void close();

public:
	void advance(const int& offset);
	void advance64(const s64& offset);
	void r(void* buffer, u32 buffer_size);
	CStreamReader* open_chunk(const u32& chunk_id);
	u32 find_chunk(u32 ID, BOOL* bCompressed = 0);
	u64 find_chunk64(u32 ID, BOOL* bCompressed = 0);
	//. CStreamReader*open_chunk_iterator(const u32 &chunk_id, CStreamReader *previous = 0); // 0 means first

public:
	//. void r_string (char *dest, u32 tgt_sz);
	//. void r_string (xr_string& dest);
	//. void skip_stringZ ();
	//. void r_stringZ (char *dest, u32 tgt_sz);
	void r_stringZ(shared_str& dest);
	//. void r_stringZ (xr_string& dest);
private:
	typedef IReaderBase<CStreamReader> inherited;
};

#include "stream_reader_inline.h"

#endif // STREAM_READER_H
