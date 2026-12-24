#pragma once
// What disk_files.h needs from Windows, for a folder of this PC. The test can let a move or a flush fail.
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fnmatch.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
typedef unsigned u32;
#define _sys_errlist sys_error
static struct { const char* operator[](int e) const { return std::strerror(e); } } sys_error;
#define _stat64 stat
#define MAX_PATH 260
#define MOVEFILE_REPLACE_EXISTING 1
enum { ERROR_INVALID_FUNCTION = 1, ERROR_DISK_FULL = 112, ERROR_NOT_SUPPORTED = 50, ERROR_INVALID_PARAMETER = 87 };
static int moves = 0, held_for = 0, slept = 0, commits = 0, commit_error = 0; static u32 _doserrno;
static bool MoveFileExA(const char* a, const char* b, u32 flags) { ++moves; if (!(flags & MOVEFILE_REPLACE_EXISTING) && !access(b, F_OK)) return false; if (std::strlen(b) >= MAX_PATH) return false; if (held_for > 0) { --held_for; return false; } return std::rename(a, b) == 0; }
static u32 GetLastError() { return u32(errno); }
static void DeleteFileA(const char* n) { unlink(n); }
static void Sleep(u32 ms) { slept += ms; }
static int _fileno(FILE* f) { return fileno(f); }
static long long size_at_commit = 0;
static int _commit(int file) { ++commits; struct stat st; size_at_commit = fstat(file, &st) ? -1 : st.st_size; _doserrno = commit_error; return commit_error ? -1 : fsync(file); }
struct search_state { DIR* dir; std::string mask; }; typedef search_state* HANDLE;
static const HANDLE INVALID_HANDLE_VALUE = nullptr;
struct WIN32_FIND_DATAA { char cFileName[MAX_PATH]; };
static bool FindNextFileA(HANDLE s, WIN32_FIND_DATAA* d)
{
	while (dirent* e = readdir(s->dir))
		if (!fnmatch(s->mask.c_str(), e->d_name, FNM_NOESCAPE)) { std::strcpy(d->cFileName, e->d_name); return true; }
	return false;
}
static void FindClose(HANDLE s) { closedir(s->dir); delete s; }
static HANDLE FindFirstFileA(const char* all, WIN32_FIND_DATAA* d)
{
	const std::string a = all; const size_t cut = a.rfind('/') + 1; std::string mask;
	for (char c : a.substr(cut)) if (c == '[') mask += "[[]"; else mask += c; // no sets in Windows' masks
	HANDLE s = new search_state{ opendir(a.substr(0, cut).c_str()), mask };
	if (FindNextFileA(s, d)) return s;
	FindClose(s); return INVALID_HANDLE_VALUE;
}
#include "disk_files.h"
