// safe_file::write against files in memory where each step can fail or the process can end, and then with the engine's
// own access to the disk (cut out of LocatorAPI.cpp by run.sh). The way it was before (empty the file, write into it)
// goes through the same accidents for comparison.
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include "safe_file.h"

struct ended {}; // the process ends here
struct memory_files
{
	struct open_file { std::string* to; bool lost; };
	typedef open_file* handle;
	std::map<std::string, std::string> disk;
	std::set<std::string> loose; // written, but still in Windows' memory: gone when the power goes
	int held = 0, pauses = 0;    // so many moves fail because another program has the file open
	bool no_flush = false;
	std::string locked;    // cannot be opened for writing nor replaced
	int steps_left = -1;   // the process ends after so many steps
	size_t room = 1 << 20; // bytes left on the disk, not counting what is there at the start
	bool can_move = true, late_error = false;
	open_file opened{};
	void step() { if (steps_left >= 0 && steps_left-- == 0) throw ended(); }
	handle open(const char* n) { step(); if (locked == n || locked == "*") return nullptr; room += disk[n].size(); disk[n].clear(); loose.insert(n); opened = { &disk[n], false }; return &opened; }
	bool write(handle f, const void* d, unsigned size)
	{
		const unsigned fits = unsigned(std::min<size_t>(size, room));
		f->to->append(static_cast<const char*>(d), fits / 2); step(); f->to->append(static_cast<const char*>(d) + fits / 2, fits - fits / 2);
		room -= fits; f->lost = fits != size;
		return late_error || !f->lost;
	}
	bool flush(handle f) { step(); for (auto& d : disk) if (&d.second == f->to && !f->lost && !no_flush) loose.erase(d.first); return !f->lost && !no_flush; }
	void pause() { ++pauses; }
	void power_cut() { for (auto& n : loose) if (disk.count(n)) disk[n].assign(disk[n].size(), '\0'); }
	bool close(handle f) { const bool ok = !f->lost; step(); return ok; }
	long long size(const char* n) { step(); return disk.count(n) ? (long long)disk[n].size() : -1; }
	bool move_over(const char* a, const char* b) { step(); if (!can_move || locked == b || held > 0) { --held; return false; } disk[b] = disk[a]; disk.erase(a); loose.erase(b); if (loose.erase(a)) loose.insert(b); return true; }
	void remove(const char* n) { step(); disk.erase(n); }
};
// as CFileWriter in w_open did it
static void old_way(memory_files& f, const char* name, const safe_file::part* p, unsigned n)
{
	memory_files::handle h = f.open(name);
	if (!h) return;
	for (unsigned i = 0; i < n; ++i) f.write(h, p[i].data, p[i].size);
	f.close(h);
}

static int bad = 0;
#define CHECK(x) do { if (!(x)) { std::printf("wrong: %s, line %d\n", #x, __LINE__); ++bad; } } while (0)

// The engine's own access to the disk, with what it calls
typedef unsigned u32;
#define _sys_errlist sys_error
struct { const char* operator[](int e) const { return std::strerror(e); } } sys_error;
#define _stat64 stat
#define MOVEFILE_REPLACE_EXISTING 1
static int moves = 0;
static int held_for = 0, slept = 0, commits = 0, commit_error = 0; static u32 _doserrno;
enum { ERROR_INVALID_FUNCTION = 1, ERROR_DISK_FULL = 112, ERROR_NOT_SUPPORTED = 50, ERROR_INVALID_PARAMETER = 87 };
static bool MoveFileExA(const char* a, const char* b, u32) { ++moves; if (held_for > 0) { --held_for; return false; } return std::rename(a, b) == 0; }
static void Sleep(u32 ms) { slept += ms; }
static int _fileno(FILE* f) { return fileno(f); }
static int _commit(int file) { ++commits; _doserrno = commit_error; return commit_error ? -1 : fsync(file); }
static u32 GetLastError() { return u32(errno); }
static void DeleteFileA(const char* n) { unlink(n); }
template <typename... A> void Msg(const char*, A...) {}
#include "disk_part.h"

static std::string content(const std::string& n) { std::string s; if (FILE* f = std::fopen(n.c_str(), "rb")) { char b[4096]; size_t k; while ((k = std::fread(b, 1, sizeof b, f))) s.append(b, k); std::fclose(f); } return s; }

int main(int, char** argv)
{
	const std::string before(900, 'o'), head("head"), body(1000, 'n'), after = head + body;
	const safe_file::part parts[2] = { { head.data(), unsigned(head.size()) }, { body.data(), unsigned(body.size()) } };
	const char* const name = "a.scop"; const char* const beside = "a.scop.tmp";
	auto disk = [&] { memory_files f; f.disk[name] = before; return f; };

	{ auto f = disk(); CHECK(safe_file::write(f, name, beside, parts, 2) == safe_file::replaced && f.disk[name] == after && f.disk.size() == 1); }
	{ memory_files f; CHECK(safe_file::write(f, name, beside, parts, 2) == safe_file::replaced && f.disk[name] == after && f.disk.size() == 1); }
	{ auto f = disk(); f.can_move = false; CHECK(safe_file::write(f, name, beside, parts, 2) == safe_file::overwritten && f.disk[name] == after && f.disk.size() == 1); }
	{ auto f = disk(); f.locked = beside; CHECK(safe_file::write(f, name, beside, parts, 2) == safe_file::overwritten && f.disk[name] == after && f.disk.size() == 1); }
	{ auto f = disk(); CHECK(safe_file::write(f, name, "", parts, 2) == safe_file::overwritten && f.disk[name] == after && f.disk.size() == 1); }
	{ auto f = disk(); f.locked = name; CHECK(safe_file::write(f, name, beside, parts, 2) == safe_file::complete_beside && f.disk[name] == before && f.disk[beside] == after); }
	{ auto f = disk(); f.held = 2; CHECK(safe_file::write(f, name, beside, parts, 2) == safe_file::replaced && f.disk[name] == after && f.disk.size() == 1 && f.pauses == 2); }
	{ auto f = disk(); f.no_flush = true; CHECK(safe_file::write(f, name, beside, parts, 2) == safe_file::kept_old && f.disk[name] == before && f.disk.size() == 1); }
	{ auto f = disk(); f.locked = "*"; CHECK(safe_file::write(f, name, beside, parts, 2) == safe_file::kept_old && f.disk[name] == before); }
	for (int late = 0; late < 2; ++late) // the error shows in the write or only when the file is closed
		for (size_t room : { 0u, 3u, 500u, 1003u })
		{
			auto f = disk(); f.room = room; f.late_error = late;
			CHECK(safe_file::write(f, name, beside, parts, 2) == safe_file::kept_old && f.disk[name] == before && f.disk.size() == 1);
		}
	{
		struct shorter : memory_files { long long size(const char* n) { return memory_files::size(n) - (std::strstr(n, ".tmp") ? 1 : 0); } } f; f.disk[name] = before;
		CHECK(safe_file::write(f, name, beside, parts, 2) == safe_file::overwritten && f.disk[name] == after && f.disk.size() == 1); // not all of it arrived beside: not moved
	}
	for (int moved = 0; moved < 2; ++moved)
	{
		// the disk fills up only while the old file is written: "complete beside" only if there is a complete one
		struct fills_up : memory_files { handle open(const char* n) { if (!std::strstr(n, ".tmp")) { handle h = memory_files::open(n); room = 3; return h; } return memory_files::open(n); } } f; f.disk[name] = before; f.can_move = false;
		if (moved) f.locked = beside;
		CHECK(safe_file::write(f, name, beside, parts, 2) == (moved ? safe_file::failed : safe_file::complete_beside_damaged) && (moved || f.disk[beside] == after));
	}
	{
		// the same, but by then the file is not held any more: the damaged old one is replaced after all
		struct fills_up : memory_files { handle open(const char* n) { handle h = memory_files::open(n); if (!std::strstr(n, ".tmp")) room = 3; return h; } } f; f.disk[name] = before; f.held = 3;
		CHECK(safe_file::write(f, name, beside, parts, 2) == safe_file::replaced && f.disk[name] == after && f.disk.size() == 1);
	}
	int lost_now = 0, lost_before = 0, ends = 0;
	for (int step = 0; step < 14; ++step)
	{
		auto f = disk(); f.steps_left = step;
		try { safe_file::write(f, name, beside, parts, 2); } catch (ended) { ++ends; }
		lost_now += f.disk[name] != before && f.disk[name] != after;
		f.power_cut();
		lost_now += f.disk[name] != before && f.disk[name] != after;
		auto g = disk(); g.steps_left = step;
		try { old_way(g, name, parts, 2); } catch (ended) {}
		lost_before += g.disk[name] != before && g.disk[name] != after;
	}
	CHECK(ends > 4 && lost_now == 0 && lost_before > 0);
	{ auto g = disk(); g.room = 0; old_way(g, name, parts, 2); CHECK(g.disk[name] != before && g.disk[name] != after); }
	std::printf("process ends or the power goes in one of 14 steps: neither the old nor the new save %d times, before the change %d times\n", lost_now, lost_before);

	// on the disk: names in other alphabets as the bytes of Windows' code page 1251 and as UTF-8
	const std::string folder = std::string(argv[1]) + "/";
	for (const char* n : { "quick.scop", "\xf1\xee\xf5\xf0\xe0\xed\xe5\xed\xe8\xe5 1.scop", "\xd0\xb7\xd0\xbe\xd0\xbd\xd0\xb0 - \xe5\x8c\xba.scop", "with 'quotes' & (brackets).scop" })
	{
		const std::string file = folder + n, tmp = file + ".tmp";
		disk_files d; moves = 0;
		CHECK(safe_file::write(d, file.c_str(), tmp.c_str(), parts, 2) == safe_file::replaced && content(file) == after);
		const safe_file::part again[1] = { { before.data(), unsigned(before.size()) } };
		CHECK(safe_file::write(d, file.c_str(), tmp.c_str(), again, 1) == safe_file::replaced && content(file) == before && moves == 2);
		held_for = 1; slept = 0; commits = 0;
		CHECK(safe_file::write(d, file.c_str(), tmp.c_str(), parts, 2) == safe_file::replaced && content(file) == after && slept == 10 && commits == 1);
		commit_error = ERROR_DISK_FULL;
		CHECK(safe_file::write(d, file.c_str(), tmp.c_str(), again, 1) == safe_file::kept_old && content(file) == after);
		commit_error = ERROR_INVALID_FUNCTION; // a drive that cannot do it
		CHECK(safe_file::write(d, file.c_str(), tmp.c_str(), again, 1) == safe_file::replaced && content(file) == before);
		commit_error = 0;
		CHECK(access(tmp.c_str(), F_OK) != 0);
	}
	{
		struct no_remove : disk_files { void remove(const char*) {} } d; // /dev/full takes nothing: a full disk
		const std::string file = folder + "quick.scop";
		CHECK(safe_file::write(d, file.c_str(), "/dev/full", parts, 2) == safe_file::kept_old && content(file) == before);
	}
	std::printf(bad ? "safe_save: FAILED\n" : "safe_save: passed\n");
	return bad != 0;
}
