// A rename over an older file, as GAMMA's scripts do it with each new autosave (.scop, then .scoc): the older file goes only
// when the new one stands in its place, and the list of files says what is on the disk.
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
typedef const char* LPCSTR; typedef char* LPSTR;
static void Msg(const char*, ...) {}
#define MOVEFILE_COPY_ALLOWED 2
#include "windows_files.h"
#include "safe_file.h"
struct xrSRWLock { int held = 0; }; static xrSRWLock* the_lock;
struct xrSRWLockGuard { xrSRWLock& l; xrSRWLockGuard(xrSRWLock& l_, bool = false) : l(l_) { if (l.held++) std::puts("wrong: locked twice"), std::exit(1); } ~xrSRWLockGuard() { --l.held; } };
static void xr_free(char* p) { std::free(p); }
static char* xr_strdup(const char* s) { return strdup(s); }
static char* xr_strlwr(char* s) { return s; }
static void VerifyPath(const char*) { if (the_lock->held) std::puts("wrong: folder made under the lock"), std::exit(1); }
static bool file_add_allocates = false;
struct CLocatorAPI
{
	struct file { LPCSTR name; u32 size_real; };
	struct less { bool operator()(const file& a, const file& b) const { return std::strcmp(a.name, b.name) < 0; } };
	typedef std::set<file, less> files_set; typedef files_set::iterator files_it;
	files_set m_files; xrSRWLock m_files_lock;
	void check_pathes() {}
	files_it file_find_it_nolock(LPCSTR n) { return m_files.find(file{ n, 0 }); }
	void file_rename(LPCSTR src, LPCSTR dest, bool bOwerwrite = true);
};
#include "rename_part.h"

static int bad = 0; static std::string folder;
#define CHECK(x) do { if (!(x)) { std::printf("wrong: %s, line %d\n", #x, __LINE__); ++bad; } } while (0)
static std::string content(const std::string& n) { FILE* f = std::fopen(n.c_str(), "rb"); if (!f) return "-"; char b[100]; const size_t k = std::fread(b, 1, sizeof b, f); std::fclose(f); return std::string(b, k); }
static void put(CLocatorAPI& fs, const std::string& n, const std::string& s) { FILE* f = std::fopen(n.c_str(), "wb"); std::fwrite(s.data(), 1, s.size(), f); std::fclose(f); fs.m_files.insert({ strdup(n.c_str()), u32(s.size()) }); }
static u32 listed(CLocatorAPI& fs, const std::string& n) { auto i = fs.file_find_it_nolock(n.c_str()); return i == fs.m_files.end() ? 0 : i->size_real; }

int main(int, char** argv)
{
	folder = argv[1]; const std::string a = folder + "user - autosave.scoc", b = folder + "char - autosave.scoc";
	for (int older = 0; older < 2; ++older) for (int held = 0; held < 2; ++held) for (int overwrite = 0; overwrite < 2; ++overwrite) for (int missing = 0; missing < 2; ++missing) for (int same = 0; same < 2; ++same)
	{
		CLocatorAPI fs; the_lock = &fs.m_files_lock; unlink(a.c_str()); unlink(b.c_str());
		put(fs, a, "new one"); if (older) put(fs, b, "old"); if (missing) unlink(a.c_str());
		held_for = held ? 1000 : 0; fs.file_rename(a.c_str(), same ? a.c_str() : b.c_str(), overwrite != 0); held_for = 0;
		const bool moved = !same && !held && !missing && (overwrite || !older);
		CHECK(content(b) == (moved ? "new one" : older ? "old" : "-") && listed(fs, b) == (moved ? 7u : older ? 3u : 0u));
		CHECK(content(a) == (moved || missing ? "-" : "new one") && listed(fs, a) == (moved ? 0u : 7u));
		CHECK(!fs.m_files_lock.held && !file_add_allocates);
		for (auto& f : fs.m_files) std::free(const_cast<char*>(f.name));
	}
	{ // held for a moment only
		CLocatorAPI fs; the_lock = &fs.m_files_lock; put(fs, a, "new one"); put(fs, b, "old"); held_for = 3; fs.file_rename(a.c_str(), b.c_str()); held_for = 0; CHECK(content(b) == "new one" && listed(fs, b) == 7 && !listed(fs, a));
		fs.file_rename("nowhere", b.c_str()); CHECK(content(b) == "new one"); for (auto& f : fs.m_files) std::free(const_cast<char*>(f.name));
	}
	std::printf(bad ? "file_rename: FAILED\n" : "file_rename: passed\n");
	return bad != 0;
}
