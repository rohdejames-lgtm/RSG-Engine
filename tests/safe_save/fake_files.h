#pragma once
// Files in memory where each step can fail, the process can end or the power can go
#include <algorithm>
#include <cstring>
#include <fnmatch.h>
#include <map>
#include <set>
#include <string>
#include <vector>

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
	bool move_over(const char* a, const char* b) { step(); if (!can_move || locked == a || locked == b || held > 0) { --held; return false; } disk[b] = disk[a]; disk.erase(a); loose.erase(b); if (loose.erase(a)) loose.insert(b); return true; }
	void remove(const char* n) { step(); if (locked != n) { disk.erase(n); loose.erase(n); } }
	bool flush_written(const char* n) { step(); if (!disk.count(n) || locked == n) return false; if (!no_flush) loose.erase(n); return true; }
	unsigned long long identity(const char* n) { step(); return disk.count(n) && locked != std::string("read ") + n ? std::hash<std::string>()(disk[n]) | 1 : 0; }
	template <typename F> void each(const char* folder, const char* mask, F&& found)
	{
		step(); std::vector<std::string> names;
		for (auto& d : disk) if (!d.first.compare(0, std::strlen(folder), folder) && !fnmatch(mask, d.first.c_str() + std::strlen(folder), 0)) names.push_back(d.first.substr(std::strlen(folder)));
		for (auto& n : names) found(n.c_str());
	}
};
