#pragma once

#include <errno.h>
#include <io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <sys/stat.h>

// The access to the disk for safe_file.h and xrGame/save_pair.h. The names go to the C library and to Windows in the same
// code page as in CFileWriter and in the scripts' io.open
struct disk_files
{
	typedef FILE* handle;
	handle open(const char* name)
	{
		FILE* file = fopen(name, "wb");
		if (!file)
			Msg("! Can't write file: '%s'. Error: '%s'.", name, _sys_errlist[errno]);
		return file;
	}
	bool write(handle file, const void* data, unsigned size) { return fwrite(data, size, 1, file) == 1; }
	bool flush(handle file)
	{
		if (fflush(file))
			return false;
		// Some network and virtual drives cannot do it; saving worked there without
		return _commit(_fileno(file)) == 0 || _doserrno == ERROR_INVALID_FUNCTION ||
			_doserrno == ERROR_NOT_SUPPORTED || _doserrno == ERROR_INVALID_PARAMETER;
	}
	bool close(handle file) { return fclose(file) == 0; }
	long long size(const char* name)
	{
		struct _stat64 st;
		return _stat64(name, &st) ? -1 : st.st_size;
	}
	bool move_over(const char* from, const char* to)
	{
		if (MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING))
			return true;
		Msg("! Can't move '%s' over '%s' (error %u)", from, to, u32(GetLastError()));
		return false;
	}
	void pause() { Sleep(10); }
	void remove(const char* name) { DeleteFileA(name); }

	// Of a file that somebody else wrote and closed. false: there is none, or another program holds it
	bool flush_written(const char* name)
	{
		FILE* file = fopen(name, "r+b");
		if (!file)
			return false;
		_commit(_fileno(file));
		fclose(file);
		return true;
	}

	// A number for the content of a file, 0 if there is no such file or it cannot be read
	unsigned long long identity(const char* name)
	{
		FILE* file = fopen(name, "rb");
		if (!file)
			return 0;
		const unsigned long long prime = 1099511628211ull;
		unsigned long long hash = 14695981039346656037ull;
		char block[16 * 1024];
		while (const size_t got = fread(block, 1, sizeof(block), file))
		{
			memset(block + got, 0, (sizeof(block) - got) % 8);
			for (size_t i = 0; i < got; i += 8)
			{
				unsigned long long word;
				memcpy(&word, block + i, 8);
				hash = (hash ^ word) * prime;
				hash ^= hash >> 32;
			}
			hash = (hash ^ got) * prime;
		}
		const bool good = !ferror(file);
		fclose(file);
		return good ? hash ? hash : 1 : 0;
	}

	// found(name without the folder) for every file of the folder that fits the mask. The folder ends with a backslash
	template <typename Found>
	void each(const char* folder, const char* mask, Found&& found)
	{
		WIN32_FIND_DATAA data;
		const HANDLE search = FindFirstFileA((std::string(folder) + mask).c_str(), &data);
		if (search == INVALID_HANDLE_VALUE)
			return;
		do
			found(data.cFileName);
		while (FindNextFileA(search, &data));
		FindClose(search);
	}
};
