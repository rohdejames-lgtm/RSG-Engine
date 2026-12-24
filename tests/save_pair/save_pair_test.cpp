// A save is <name>.scop (engine) and <name>.scoc (scripts, written first). Whatever fails and wherever the game ends, the two
// files a load finds must be of the same save. The files carry the number of their save; saves run as in the engine's save(),
// with the scripts writing as GAMMA's do. "old way" is the same without save_pair.
#include <cstdarg>
#include <cstdio>
#include <functional>
#include <random>
#include "fake_files.h"
static bool talk = false;
static void Msg(const char* f, ...) { if (talk) { va_list a; va_start(a, f); std::vprintf(f, a); va_end(a); std::puts(""); } }
#include "save_pair.h"
#include "windows_files.h"

static int bad = 0;
#define CHECK(x) do { if (!(x)) { std::printf("wrong: %s, line %d\n", #x, __LINE__); ++bad; } } while (0)

enum scripts { write_all, write_half, write_empty, write_nothing, write_missing, write_failed }; // missing: they have written before. failed: an error ended them
static std::string scop(int v) { return "scop " + std::to_string(v) + std::string(40 + v % 7, 'e'); }
static std::string scoc(int v) { return "scoc " + std::to_string(v) + std::string(60 + v % 5, 's'); }

template <typename Files>
static safe_file::result save(Files& f, const std::string& base, int v, scripts how, bool old_way = false, const char** fault = nullptr)
{
	const std::string a = base + ".scop", b = base + ".scoc", engine = scop(v), script = scoc(v);
	save_pair<Files> pair(f);
	if (!old_way) pair.before_scripts(a.c_str());
	if (how < write_nothing)
		if (typename Files::handle h = f.open(b.c_str()))
		{
			if (how != write_empty) f.write(h, script.data(), unsigned(how == write_half ? 20 : script.size()));
			f.close(h);
		}
	pair.after_scripts(how == write_failed, how == write_missing);
	const safe_file::part part = { engine.data(), unsigned(engine.size()) };
	auto write_scop = [&] { return safe_file::write(f, a.c_str(), (a + ".tmp").c_str(), &part, 1); };
	const safe_file::result r = old_way ? write_scop() : pair.write(write_scop);
	if (fault) *fault = pair.scripts_fault();
	return r;
}

// Of which save a file is, -1 if there is none, -2 if it is no whole file
static int number(const memory_files& f, const std::string& name, std::string (*content)(int))
{
	const auto i = f.disk.find(name);
	if (i == f.disk.end()) return -1;
	const int v = i->second.size() > 5 ? std::atoi(i->second.c_str() + 5) : 0;
	return i->second == content(v) ? v : -2;
}
static int engine_of(const memory_files& f, const std::string& base) { return number(f, base + ".scop", scop); }
static int script_of(const memory_files& f, const std::string& base) { return number(f, base + ".scoc", scoc); }
static size_t aside(const memory_files& f) { size_t n = 0; for (auto& d : f.disk) n += d.first.size() > 4 && !d.first.compare(d.first.size() - 4, 4, ".old"); return n; }

struct short_names : memory_files { template <typename F> void each(const char*, const char*, F&& found) { found("a b.scoc.0123456789abcdef.old"); } };
static void one_by_one()
{
	const std::string n = "s/a";
	const char* fault;
	auto old = [&](bool with_scoc = true) { memory_files f; f.disk[n + ".scop"] = scop(1); if (with_scoc) f.disk[n + ".scoc"] = scoc(1); return f; };
	auto pair_is = [&](const memory_files& f, int a, int b, size_t files) { return engine_of(f, n) == a && script_of(f, n) == b && f.disk.size() == files; };
	{ auto f = old(); CHECK(save(f, n, 2, write_all) == safe_file::replaced && pair_is(f, 2, 2, 2)); }
	{ memory_files f; CHECK(save(f, n, 2, write_all) == safe_file::replaced && pair_is(f, 2, 2, 2)); }                       // a new name
	{ auto f = old(false); CHECK(save(f, n, 2, write_all) == safe_file::replaced && pair_is(f, 2, 2, 2)); }                  // an older save without .scoc
	{ auto f = old(false); CHECK(save(f, n, 2, write_nothing) == safe_file::replaced && pair_is(f, 2, -1, 1)); }             // a game whose scripts write none
	// never the engine's part alone or beside an older scripts' part, once the scripts have one
	{ auto f = old(); CHECK(save(f, n, 2, write_nothing, false, &fault) == safe_file::kept_old && fault && std::strstr(fault, "wrote no part") && pair_is(f, 1, 1, 2)); }
	for (scripts how : { write_missing, write_failed })
	{
		auto why = [&] { return fault && std::strstr(fault, how == write_failed ? "a script failed" : "wrote no part"); };
		{ auto f = old(); for (int twice = 0; twice < 2; ++twice) CHECK(save(f, n, 2, how, false, &fault) == safe_file::kept_old && why() && pair_is(f, 1, 1, 2)); CHECK(save(f, n, 3, write_all, false, &fault) == safe_file::replaced && !fault && pair_is(f, 3, 3, 2)); }
		{ memory_files f; CHECK(save(f, n, 2, how, false, &fault) == safe_file::kept_old && why() && pair_is(f, -1, -1, 0)); } // a new name
		{ auto f = old(false); CHECK(save(f, n, 2, how, false, &fault) == safe_file::kept_old && why() && pair_is(f, 1, -1, 1)); }
	}
	// the old .scoc could not be set aside and still lies there: not the one of this save
	{ auto f = old(); f.locked = "read " + n + ".scop"; CHECK(save(f, n, 2, write_failed, false, &fault) == safe_file::kept_old && fault && std::strstr(fault, "a script failed") && pair_is(f, 1, 1, 2)); }
	{ memory_files f; CHECK(!save_pair<memory_files>::has_scripts_part(f, "s/a.scop")); f.disk[n + ".scoc"] = ""; CHECK(!save_pair<memory_files>::has_scripts_part(f, "s/a.scop")); f.disk[n + ".scoc"] = "x"; CHECK(save_pair<memory_files>::has_scripts_part(f, "s/a.scop")); }
	{ memory_files f; CHECK(save(f, n, 2, write_nothing) == safe_file::replaced && pair_is(f, 2, -1, 1)); }

	for (scripts how : { write_all, write_half, write_empty, write_nothing, write_missing, write_failed })
	{
		{ auto f = old(); f.no_flush = true; CHECK(save(f, n, 2, how) == safe_file::kept_old && pair_is(f, 1, 1, 2)); }         // the engine's part cannot be written
		{ memory_files f; f.no_flush = true; CHECK(save(f, n, 2, how) == safe_file::kept_old && pair_is(f, -1, -1, 0)); }       // the same, a new name: nothing is left
		{ auto f = old(false); f.no_flush = true; CHECK(save(f, n, 2, how) == safe_file::kept_old && pair_is(f, 1, -1, 1)); }
		{ auto f = old(); f.locked = n + ".scop"; const auto r = save(f, n, 2, how);                                            // another program holds the .scop
			CHECK(r == (how >= write_empty ? safe_file::kept_old : safe_file::complete_beside) && engine_of(f, n) == 1 && script_of(f, n) == 1);
			CHECK(how != write_all || f.disk[n + ".scop.tmp"] == scop(2) && f.disk[n + ".scoc.tmp"] == scoc(2) && f.disk.size() == 4);
			f.locked.clear(); CHECK(save(f, n, 3, write_all) == safe_file::replaced && pair_is(f, 3, 3, 2)); }                    // and the next save cleans up
	}
	for (size_t room : { 0, 10, 40, 70, 100 }) // the disk is full
	{
		auto f = old(); f.room = room; const auto r = save(f, n, 2, write_all, false, &fault);
		CHECK(!safe_file::is_written(r) && pair_is(f, 1, 1, 2));
		memory_files g; g.room = room; CHECK(!safe_file::is_written(save(g, n, 2, write_all, false, &fault)) && pair_is(g, -1, -1, 0));
	}
	{ auto f = old(); CHECK(save(f, n, 2, write_empty, false, &fault) == safe_file::kept_old && fault && std::strstr(fault, "empty") && pair_is(f, 1, 1, 2)); }
	// another program holds the .scoc: neither set aside nor written, so the .scop must stay as well
	{ auto f = old(); f.locked = n + ".scoc"; CHECK(save(f, n, 2, write_all, false, &fault) == safe_file::kept_old && fault && std::strstr(fault, "holds") && pair_is(f, 1, 1, 2)); }
	// held only while it should be set aside: the scripts write over it, a good save as before
	{ auto f = old(); f.held = 3; CHECK(save(f, n, 2, write_all, false, &fault) == safe_file::replaced && !fault && pair_is(f, 2, 2, 2)); }
	// an old .scop that cannot be read has no number: nothing is set aside, as it always was
	{ auto f = old(); f.locked = "read " + n + ".scop"; CHECK(save(f, n, 2, write_all) == safe_file::replaced && pair_is(f, 2, 2, 2) && f.pauses == 2); }

	// Windows also finds files by their short names: one of another save must not go
	{ short_names f; f.disk = old().disk; f.disk["s/a b.scoc.0123456789abcdef.old"] = "x"; CHECK(save(f, n, 2, write_all) == safe_file::replaced && f.disk.count("s/a b.scoc.0123456789abcdef.old")); }

	// Not put back (held): the next load does it, and a next save that fails as well does not take the wrong one for the old one
	struct holds_back : memory_files { bool holds = true; bool move_over(const char* a, const char* b) { return !(holds && std::strstr(a, ".old")) && memory_files::move_over(a, b); } };
	for (int again = 0; again < 3; ++again)
	{
		holds_back f; f.disk = old().disk; f.no_flush = true;
		CHECK(!safe_file::is_written(save(f, n, 2, write_all)) && engine_of(f, n) == 1 && script_of(f, n) == 2 && aside(f) == 1);
		if (again == 1) { CHECK(!safe_file::is_written(save(f, n, 3, write_all)) && aside(f) == 1); }
		if (again == 2) { f.no_flush = false; CHECK(save(f, n, 3, write_all) == safe_file::replaced && pair_is(f, 3, 3, 2)); continue; }
		f.holds = false; CHECK(save_pair<holds_back>::recover(f, "s/") == 1 && pair_is(f, 1, 1, 2));
	}

	// What must not come back: another .scop is there by now, or none; and names that only look like it
	{
		auto f = old(); f.steps_left = 12; try { save(f, n, 2, write_all); } catch (ended) {} f.steps_left = -1;
		CHECK(aside(f) == 1);
		auto g = f; g.disk[n + ".scop"] = scop(9); g.disk[n + ".scoc"] = scoc(9); auto before = g.disk; CHECK(save_pair<memory_files>::recover(g, "s/") == 0 && g.disk == before);
		g = f; g.disk.erase(n + ".scop"); before = g.disk; CHECK(save_pair<memory_files>::recover(g, "s/") == 0 && g.disk == before);
		g = old(); for (const char* x : { ".scoc.old", ".scoc.12.old", ".scoc.0123456789abcdeg.old", ".scoc.0000000000000000.old", ".scocx.0123456789abcdef.old", ".0123456789abcdef.old" }) g.disk[n + x] = "x";
		g.disk["s/.0123456789abcdef.old"] = "x"; before = g.disk; CHECK(save_pair<memory_files>::recover(g, "s/") == 0 && g.disk == before);
		// a good save removes what is left of its own name only
		g = f; const std::string left = [&] { for (auto& d : f.disk) if (d.first.find(".old") != std::string::npos) return d.first; return std::string(); }();
		g.disk["s/a b.scoc" + left.substr(n.size() + 5)] = "x"; g.steps_left = -1;
		CHECK(save(g, n, 5, write_all) == safe_file::replaced && engine_of(g, n) == 5 && script_of(g, n) == 5 && aside(g) == 1);
	}
}

// Files that are not ours stay, whatever a save or a load does: only <name>.scoc.<16 digits>.old, <name>.scop.tmp and
// <name>.scoc.tmp of the save that is written may go
static void not_ours()
{
	const std::string n = "s/a"; std::map<std::string, std::string> others;
	for (const char* x : { "a.scoc.old", "a.scop.old", "a.old", "a.tmp", "a.dds", "a.dds.tmp", "a.scoc.bak", "a.scoc.12.old", "a.scoc.0123456789abcdeg.old", "a.scoc.0000000000000000.old", "a.scoc.0123456789abcdef0.old",
		"a.scoc.0123456789abcdef.old2", "a.scoc.0123456789abcdef.old.old", "a.scoc.0123456789abcdef", "a.scoc_0123456789abcdef.old", "a.scop.0123456789abcdef.old", "a.scoc.x.0123456789abcdef.old", "a.scocx.0123456789abcdef.old", "a.scop.tmp.old", "a.scop.tmp2", "a.xscop.tmp",
		"b.scop", "b.scoc", "b.scop.tmp", "b.scoc.tmp", "b.scoc.0123456789abcdef.old", "ba.scoc.0123456789abcdef.old", "aa.scop.tmp", "aa.scoc.tmp", "a a.scoc.0123456789abcdef.old", ".scoc.0123456789abcdef.old", "sub/a.scop.tmp", "notes.txt" }) others[std::string("s/") + x] = x;
	const std::string ours[] = { n + ".scoc.0123456789abcdef.old", n + ".scoc.fedcba9876543210.old", n + ".scop.tmp", n + ".scoc.tmp" };
	auto left = [&](const memory_files& f) { for (auto& o : others) { const auto i = f.disk.find(o.first); if (i == f.disk.end() || i->second != o.second) { std::printf("gone or changed: %s\n", o.first.c_str()); return false; } } return true; };
	for (int older = 0; older < 2; ++older) for (int fails = 0; fails < 3; ++fails)
	{
		memory_files f; f.disk = others; for (auto& o : ours) f.disk[o] = "left";
		if (older) { f.disk[n + ".scop"] = scop(1); f.disk[n + ".scoc"] = scoc(1); }
		if (fails == 1) f.no_flush = true;
		if (fails == 2) f.locked = n + ".scop";
		const bool good = safe_file::is_written(save(f, n, 2, write_all)); f.locked.clear();
		CHECK(good == !fails && left(f)); if (good) CHECK(f.disk.size() == others.size() + 2);
		CHECK(save_pair<memory_files>::recover(f, "s/") == 0 && left(f));
	}
}

// Nothing could be set aside, so the scripts wrote over the old .scoc, and then something fails: the .scoc is never lost
static void nothing_aside()
{
	const std::string n = "s/a"; const char* fault;
	auto old = [&](auto f) { f.disk[n + ".scop"] = scop(1); f.disk[n + ".scoc"] = scoc(1); return f; };
	{ auto f = old(memory_files()); f.held = 3; f.no_flush = true; CHECK(!safe_file::is_written(save(f, n, 2, write_all)) && engine_of(f, n) == 1 && script_of(f, n) == 2 && f.disk.size() == 2); }
	{ memory_files f; f.disk[n + ".scoc"] = scoc(1); f.no_flush = true; CHECK(!safe_file::is_written(save(f, n, 2, write_nothing)) && script_of(f, n) == 1 && f.disk.size() == 1); } // alone, of a save without .scop
	struct scop_held : memory_files { bool move_over(const char* a, const char* b) { return !std::strstr(b, ".scop") && !(std::strstr(b, ".old")) && memory_files::move_over(a, b); } handle open(const char* x) { return !std::strcmp(x, "s/a.scop") ? nullptr : memory_files::open(x); } };
	{ auto f = old(scop_held()); CHECK(save(f, n, 2, write_all) == safe_file::complete_beside && engine_of(f, n) == 1 && script_of(f, n) == 2 && !f.disk.count(n + ".scoc.tmp")); }
	// written by the scripts, then held by another program: it is there, so the save is good
	struct held_after : memory_files { bool flush_written(const char*) { return false; } };
	{ auto f = old(held_after()); f.held = 3; CHECK(save(f, n, 2, write_all, false, &fault) == safe_file::replaced && !fault && engine_of(f, n) == 2 && script_of(f, n) == 2); }
	// the disk fills up while the old .scop is written over: the new pair lies there as .tmp, the old .scoc is back
	struct fills_up : memory_files { handle open(const char* x) { handle h = memory_files::open(x); if (!std::strcmp(x, "s/a.scop")) room = 3; return h; } bool move_over(const char* a, const char* b) { return !std::strstr(b, ".scop") && memory_files::move_over(a, b); } };
	{ auto f = old(fills_up()); CHECK(save(f, n, 2, write_all) == safe_file::complete_beside_damaged && script_of(f, n) == 1 && f.disk[n + ".scop.tmp"] == scop(2) && f.disk[n + ".scoc.tmp"] == scoc(2)); }
}

// The process ends, or the power goes, in every step; then the next start with its load
static void every_step()
{
	const std::string n = "s/a"; int runs = 0, wrong[2] = {}, wrong_old[2] = {};
	for (int with_old = 0; with_old < 2; ++with_old)
		for (int fails = 0; fails < 3; ++fails)
			for (int power = 0; power < 2; ++power)
				for (int step = 0; step < 60; ++step)
					for (int old_way = 0; old_way < 2; ++old_way)
					{
						memory_files f;
						if (with_old) { f.disk[n + ".scop"] = scop(1); f.disk[n + ".scoc"] = scoc(1); }
						if (fails == 1) f.no_flush = true;
						if (fails == 2) f.locked = n + ".scop";
						f.steps_left = step; bool end = false;
						try { save(f, n, 2, write_all, old_way); } catch (ended) { end = true; }
						if (!end) break;
						if (power) f.power_cut();
						f.steps_left = -1; f.locked.clear(); f.no_flush = false;
						if (!old_way) { ++runs; save_pair<memory_files>::recover(f, "s/"); }
						const int a = engine_of(f, n), b = script_of(f, n);
						(old_way ? wrong_old : wrong)[power] += a != -1 && a != b || a == -1 && with_old;
						if (!old_way) CHECK(save(f, n, 3, write_all) == safe_file::replaced && engine_of(f, n) == 3 && script_of(f, n) == 3 && aside(f) == 0 && f.disk.size() == 2);
					}
	CHECK(runs > 150 && !wrong[0] && !wrong[1] && wrong_old[0] > 10);
	std::printf("the game ends in one of %d steps: the two files are not of one save %d times, %d with a power cut; before the change %d and %d\n", runs / 2, wrong[0], wrong[1], wrong_old[0], wrong_old[1]);
}

// Long random lives of a folder of saves: good and failed saves, ends in any step, scripts that rename autosaves after a load,
// write into the .scoc of an older save, delete and copy saves
static int lives(bool old_way)
{
	std::mt19937 random(7); int mixed = 0, version = 0; auto chance = [&](int n) { return random() % n == 0; };
	for (int life = 0; life < 300; ++life)
	{
		memory_files f; const std::string names[] = { "s/user - autosave", "s/quick 1", "s/quick 2", "s/hero - autosave - level" };
		auto drop = [&](const std::string& x) { f.disk.erase(x); f.loose.erase(x); };
		auto has = [&](const std::string& n) { return f.disk.count(n + ".scop") && f.disk.count(n + ".scoc"); };
		for (int i = 0; i < 60; ++i)
		{
			const std::string& n = names[random() % 3];
			bool end = false;
			if (chance(4)) f.steps_left = int(random() % 40);
			if (chance(6)) f.no_flush = true; else if (chance(6)) { f.locked = n + (chance(2) ? ".scop" : ".scoc"); if (!f.disk.count(f.locked)) f.locked.clear(); } else if (chance(6)) f.room = random() % 150; else if (chance(6)) f.held = int(random() % 3); // more: see "held only while" above
			char how[200]; std::snprintf(how, sizeof how, "save of '%s', ends in step %d, flush %d, held '%s' %d times, room %zu", n.c_str(), f.steps_left, !f.no_flush, f.locked.c_str(), f.held, f.room);
			try { save(f, n, ++version, chance(12) ? write_empty : write_all, old_way); } catch (ended) { end = true; }
			if (end && chance(3)) f.power_cut();
			f.steps_left = -1; f.no_flush = false; f.locked.clear(); f.room = 1 << 20; f.held = 0;
			if (end || chance(3)) // a load, then what scripts do
			{
				if (!old_way) save_pair<memory_files>::recover(f, "s/");
				if (has(names[0])) for (const char* e : { ".scop", ".scoc" }) { f.move_over((names[0] + e).c_str(), (names[3] + e).c_str()); }
				const std::string& other = names[1 + random() % 2];
				if (chance(4)) for (const char* e : { ".scop", ".scoc" }) drop(other + e);
				else if (chance(4) && has(other)) for (const char* e : { ".scop", ".scoc" }) { drop(names[0] + e); f.disk[names[0] + e] = f.disk[other + e]; }
			}
			for (const std::string& s : names)
			{
				const int a = engine_of(f, s), b = script_of(f, s);
				if (a != -1 && a != b) { ++mixed; if (!old_way && mixed < 4) std::printf("life %d, '%s': %d with %d after save %d (%s)\n", life, s.c_str(), a, b, version, how); drop(s + ".scop"); drop(s + ".scoc"); }
			}
		}
	}
	return mixed;
}

// The engine's own access to the disk, in a folder of this PC
static void on_disk(const std::string& folder)
{
	disk_files d;
	auto content = [](const std::string& n) { std::string s; if (FILE* f = std::fopen(n.c_str(), "rb")) { char b[4096]; size_t k; while ((k = std::fread(b, 1, sizeof b, f))) s.append(b, k); std::fclose(f); } return s; };
	auto put = [](const std::string& n, const std::string& s) { FILE* f = std::fopen(n.c_str(), "wb"); std::fwrite(s.data(), 1, s.size(), f); std::fclose(f); };
	auto files = [&] { size_t n = 0; d.each(folder.c_str(), "*", [&](const char* x) { n += x[0] != '.'; }); return n; };
	for (const char* name : { "quick [1]", "\xf1\xee\xf5\xf0\xe0\xed\xe5\xed\xe8\xe5 1", "\xd0\xb7\xd0\xbe\xd0\xbd\xd0\xb0 - \xe5\x8c\xba", "with 'quotes' & (brackets)" })
	{
		const std::string n = folder + name;
		CHECK(save(d, n, 1, write_all) == safe_file::replaced && content(n + ".scop") == scop(1) && content(n + ".scoc") == scoc(1) && files() == 2);
		commit_error = ERROR_DISK_FULL; CHECK(save(d, n, 2, write_all) == safe_file::kept_old && content(n + ".scop") == scop(1) && content(n + ".scoc") == scoc(1) && files() == 2); commit_error = 0;
		CHECK(save(d, n, 3, write_all) == safe_file::replaced && content(n + ".scop") == scop(3) && content(n + ".scoc") == scoc(3) && files() == 2);
		{ save_pair<disk_files> p(d); p.before_scripts((n + ".scop").c_str()); } // the game ends before the scripts have written
		CHECK(content(n + ".scoc").empty() && save_pair<disk_files>::recover(d, folder.c_str()) == 1 && content(n + ".scoc") == scoc(3) && files() == 2);
		{ save_pair<disk_files> p(d); p.before_scripts((n + ".scop").c_str()); put(n + ".scoc", "half"); }
		CHECK(files() == 3 && save_pair<disk_files>::recover(d, folder.c_str()) == 1 && content(n + ".scoc") == scoc(3) && files() == 2);
		d.remove((n + ".scop").c_str()); d.remove((n + ".scoc").c_str());
	}
	// the number depends on every byte and on the length
	std::string big(300000, 'a'); std::set<unsigned long long> numbers; const std::string n = folder + "n";
	auto add = [&] { put(n, big); numbers.insert(d.identity(n.c_str())); };
	add(); const unsigned long long first = d.identity(n.c_str()); size_t count = 1;
	for (size_t at : { 0u, 1u, 7u, 8u, 16383u, 16384u, 150000u, 299999u }) { big[at] = 'b'; add(); big[at] = 'a'; ++count; }
	big += '\0'; add(); big += '\0'; add(); big.resize(16384); add(); big.clear(); add(); count += 4;
	big.assign(300000, 'a'); put(n, big); CHECK(numbers.size() == count && !numbers.count(0) && d.identity(n.c_str()) == first && d.identity((n + "?").c_str()) == 0); d.remove(n.c_str());
	slept = 0; const std::string longest = folder + std::string(240 - folder.size(), 'x'); // no room for the longer name
	CHECK(save(d, longest, 1, write_all) == safe_file::replaced && save(d, longest, 2, write_all) == safe_file::replaced && files() == 2 && !slept);
}

int main(int, char** argv)
{
	one_by_one(); not_ours(); nothing_aside(); every_step();
	const int now = lives(false), before = lives(true);
	std::printf("random lives with 18000 saves: two files of different saves %d times, before the change %d\n", now, before);
	CHECK(now == 0 && before > 500);
	on_disk(std::string(argv[1]) + "/");
	std::printf(bad ? "save_pair: FAILED\n" : "save_pair: passed\n");
	return bad != 0;
}
