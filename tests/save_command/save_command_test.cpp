// The engine's save() against just enough of a game, on a disk that can be slow, full or broken: with mt_save the same files
// come out as without it, of the moment of the save and not of a later one, and whoever needs the result waits for it.
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include <string>
#include <vector>
typedef const char* LPCSTR; typedef char string_path[260];
static std::mutex log_lock; static std::vector<std::string> events;
static void event(const std::string& s) { std::lock_guard<std::mutex> g(log_lock); events.push_back(s); }
static void Msg(const char* f, ...) { char b[1000]; va_list a; va_start(a, f); std::vsnprintf(b, sizeof b, f, a); va_end(a); if (!std::strstr(b, "Save times")) event(b); }
#ifdef _WIN32
#include "windows_native.h"
#else
#include "windows_files.h"
#endif
#include "save_pair.h"
#include "save_worker.h"

static int bad = 0;
#define CHECK(x) do { if (!(x)) { std::printf("wrong: %s, line %d\n", #x, __LINE__); ++bad; } } while (0)
#define PROF_EVENT(...)
#define PROF_CAT(x)
#define SAVE_EXTENSION ".scop"
#define ENGINE_LUA_ALIFE_STORAGE_MANAGER_CALLBACKS
enum { ALIFE_VERSION = 6, ALIFE_VERSION_WIDE_IDS = 7 };
static std::atomic<u32> g_wide_ids_written{ 0 };
static void xr_strcpy(string_path& d, const char* s) { std::snprintf(d, sizeof d, "%s", s); }
static void strncpy_s(char* d, size_t size, const char* s, size_t n) { std::snprintf(d, std::min(size, n + 1), "%s", s); }
static int xr_strlen(const char* s) { return int(std::strlen(s)); }
static void strconcat(size_t n, char* d, const char* a, const char* b) { const std::string s = std::string(a) + b; std::snprintf(d, n, "%s", s.c_str()); }
template <typename T> T* xr_new() { return new T(); }
template <typename T> void xr_delete(T*& p) { delete p; p = nullptr; }
static void* xr_malloc(size_t n) { return std::malloc(n); }
static void xr_free(void* p) { std::free(p); }
struct CTimer { std::chrono::steady_clock::time_point t; void Start() { t = std::chrono::steady_clock::now(); } float GetElapsed_ms_f() { return std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t).count(); } };
struct CMemoryWriter { std::vector<char> v; void w(const void* p, size_t n) { v.insert(v.end(), (const char*)p, (const char*)p + n); } u32 tell() { return u32(v.size()); } char* pointer() { return v.data(); }
	u32 size() { return tell(); } void reserve(u32 n) { v.reserve(n); } };
static u32 rtc_csize(u32 n) { return n + 100; }
static u32 rtc_compress(void* d, u32, const void* s, u32 n) { for (u32 i = 0; i < n; ++i) ((char*)d)[i] = ((const char*)s)[i] ^ 1; return n; }
static void _initialize_cpu_thread() {} static void thread_name(const char*) {}

static std::string folder; static std::mutex hook_lock; static std::function<void()> hook;
static void while_writing(std::function<void()> f) { std::lock_guard<std::mutex> g(hook_lock); hook = f; }
struct { struct P { const char* m_Path; } p; P* get_path(const char*) { p.m_Path = folder.c_str(); return &p; }
	void update_path(string_path& d, const char*, const char* n) { strconcat(sizeof d, d, folder.c_str(), n); }
	safe_file::result w_replace(const char* n, const safe_file::part* p, u32 c) { std::function<void()> h; { std::lock_guard<std::mutex> g(hook_lock); h = hook; } if (h) h(); disk_files f; return safe_file::write(f, n, (std::string(n) + ".tmp").c_str(), p, c); }
	void w_replaced(const char*) { event("on the list"); } } FS;

namespace luabind { struct dead_objects { static inline bool last_call_failed = false; static inline unsigned ended_apart = 0; }; }
// The game: a state that goes on after the save, and scripts that write their half first
static std::vector<int> world(200000, 1); static int script_state = 1; static bool scripts_write = true, script_fails = false, script_partly = false;
static std::string content(const std::string& n) { std::string s; if (FILE* f = std::fopen((folder + n).c_str(), "rb")) { char b[4096]; size_t k; while ((k = std::fread(b, 1, sizeof b, f))) s.append(b, k); std::fclose(f); } return s; }
static std::function<void()> scripts_do; // GAMMA answers an error in the scripts with a save of its own, from within this one
static void before_save(const char* given) { const std::string name = given; /* a script gets a copy */ event("scripts before"); if (scripts_do) { auto f = scripts_do; scripts_do = nullptr; f(); } luabind::dead_objects::ended_apart += script_partly; luabind::dead_objects::last_call_failed = script_fails; if (!scripts_write || script_fails) return; const std::string n = folder + name; if (FILE* f = std::fopen((n.substr(0, n.size() - 5) + ".scoc").c_str(), "wb")) { std::fprintf(f, "scripts %d", script_state); std::fclose(f); } }
namespace luabind { template <typename T> struct functor { void (*f)(const char*) = nullptr; void operator()(const char* n) { f(n); } }; }
struct { bool functor(const char* n, luabind::functor<void>& f) { f.f = std::strstr(n, "before") ? before_save : [](const char* s) { event(std::string("scripts after ") + s); }; return true; } } engine_;
struct { decltype(engine_)& script_engine() { return engine_; } } ai_; static auto& ai() { return ai_; }
static string_path g_last_saved_game = "first";
struct part_of_game { size_t from, to; void save(CMemoryWriter& w) { w.w(&world[from], (to - from) * sizeof(int)); } };
struct CALifeStorageManager
{
	string_path m_save_name = "first.scop"; part_of_game parts[5] = { { 0, 10 }, { 10, 20 }, { 20, 1000 }, { 1000, 190000 }, { 190000, 200000 } };
	part_of_game& header() { return parts[0]; } part_of_game& time_manager() { return parts[1]; } part_of_game& spawns() { return parts[2]; } part_of_game& objects() { return parts[3]; } part_of_game& registry() { return parts[4]; }
	~CALifeStorageManager();
	void save(LPCSTR save_name = 0, bool update_name = true, bool beside_the_game = false);
	static void finish_save(); static void poll_save(); static void when_saved(void (*report)(bool)); static bool last_save_failed(); static bool last_save_partly(); static void save_asked(); static void before_crash_save();
};
#include "save_part.h"

static void report(bool failed) { event(failed ? "shown: NOT saved" : CALifeStorageManager::last_save_partly() ? "shown: partly" : "shown: saved"); }
static void go_on() { for (int& w : world) ++w; ++script_state; } // what a next frame does to the state
static u32 version_now = ALIFE_VERSION;
static bool holds(const std::string& name, int state, int script) // the pair is of this state
{
	const std::string a = content(name + ".scop"); if (a.size() != 12 + world.size() * sizeof(int)) return false;
	u32 head[3]; std::memcpy(head, a.data(), 12); if (head[0] != u32(-1) || head[1] != version_now || head[2] != world.size() * sizeof(int)) return false;
	std::string b = a.substr(12); for (char& c : b) c ^= 1;
	const int* w = reinterpret_cast<const int*>(b.data()); for (size_t i = 0; i < world.size(); ++i) if (w[i] != state) return false;
	return content(name + ".scoc") == "scripts " + std::to_string(script);
}
static void clear() { std::lock_guard<std::mutex> g(log_lock); events.clear(); }
static bool happened(const char* s) { std::lock_guard<std::mutex> g(log_lock); for (auto& e : events) if (e.find(s) != std::string::npos) return true; return false; }
static void frames_until_there() { for (int i = 0; s_job && i < 5000; ++i) { CALifeStorageManager::poll_save(); std::this_thread::sleep_for(std::chrono::milliseconds(1)); } }
static size_t files() { disk_files d; size_t n = 0; d.each(folder.c_str(), "*", [&](const char* x) { n += x[0] != '.'; }); return n; }

// A game that saves without a pause is killed at any moment, again and again on the same folder. After each time the next start
// must find, for every name, two whole files of one save, and none older than the last save that was reported as good
#include <random>
#ifndef _WIN32
#include <signal.h>
#include <sys/mman.h>
#include <sys/wait.h>
#endif
static int whole_state(const std::string& name) // -1: no such file, -2: not whole
{
	const std::string a = content(name + ".scop"); if (a.empty()) return access((folder + name + ".scop").c_str(), F_OK) ? -1 : -2;
	if (a.size() != 12 + world.size() * sizeof(int)) return -2;
	int first; std::memcpy(&first, a.data() + 12, 4); first ^= 0x01010101; return holds(name, first, first) ? first : -2;
}
static const char* const names[] = { "one", "two two", "three" };
[[noreturn]] static void play(int round, unsigned seed, std::atomic<int>* good)
{
	g_mt_save = round % 4 != 0; std::mt19937 r(seed); auto* game = new CALifeStorageManager; const int start = 1 + round * 10000;
	for (int& w : world) w = start;
	script_state = start;
	for (;;)
	{
		const int n = r() % 3, state = world[0]; CALifeStorageManager::save_asked(); game->save(names[n], true, true); go_on();
		if (r() % 3) { while (s_job) CALifeStorageManager::poll_save(); if (!CALifeStorageManager::last_save_failed()) good[n] = state; } // else the next save comes at once
	}
}
#ifdef _WIN32
// The game is this program once more, ended by TerminateProcess
static std::atomic<int>* shared(const char* name) { return static_cast<std::atomic<int>*>(MapViewOfFile(CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 4096, name), FILE_MAP_ALL_ACCESS, 0, 0, 0)); }
#endif
static int killed()
{
#ifdef _WIN32
	char self[MAX_PATH]; GetModuleFileNameA(nullptr, self, MAX_PATH); const std::string map = "save_command_" + std::to_string(GetCurrentProcessId()); auto* const good = shared(map.c_str());
#else
	auto* const good = static_cast<std::atomic<int>*>(mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0));
#endif
	std::mt19937 random(5); int came_back = 0, unfinished = 0, wrong = 0; const int rounds = 400;
	for (int round = 0; round < rounds; ++round)
	{
		const unsigned seed = random();
#ifdef _WIN32
		std::string line = "\"" + std::string(self) + "\" \"" + folder + "\" game " + std::to_string(round) + " " + std::to_string(seed) + " " + map;
		STARTUPINFOA start = {}; start.cb = sizeof start; PROCESS_INFORMATION game = {}; if (!CreateProcessA(nullptr, &line[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &start, &game)) { std::printf("no process\n"); return 1; }
		Sleep(10 + random() % 40); TerminateProcess(game.hProcess, 9); WaitForSingleObject(game.hProcess, INFINITE); CloseHandle(game.hThread); CloseHandle(game.hProcess);
#else
		const pid_t game_process = fork();
		if (!game_process)
		{
			play(round, seed, good);
		}
		usleep(1000 + random() % 20000); kill(game_process, SIGKILL); waitpid(game_process, nullptr, 0);
#endif
		disk_files d; d.each(folder.c_str(), "*.old", [&](const char*) { ++unfinished; }); came_back += save_pair<disk_files>::recover(d, folder.c_str());
		for (int n = 0; n < 3; ++n)
		{
			const int found = whole_state(names[n]);
			if (found == -2 || found < good[n] && !(found == -1 && !good[n])) { if (++wrong < 5) std::printf("wrong: round %d, '%s': found %d, saved for certain %d\n", round, names[n], found, good[n].load()); }
		}
	}
	auto* game = new CALifeStorageManager; g_mt_save = 0; for (const char* n : names) game->save(n); CHECK(files() == 6); delete game;
	std::printf("killed %d times while saving: %d times an old scripts' part lay aside, %d came back, %d wrong\n", rounds, unfinished, came_back, wrong);
	CHECK(!wrong && came_back > 10 && unfinished > came_back);
	std::printf(bad ? "save_command, killed: FAILED\n" : "save_command, killed: passed\n");
	return bad != 0;
}

int main(int count, char** argv)
{
	std::setvbuf(stdout, nullptr, _IOLBF, 1000); // a sanitizer that ends the test must not take the lines with it
	folder = argv[1];
#ifdef _WIN32
	if (count > 5) play(std::atoi(argv[3]), unsigned(std::strtoul(argv[4], nullptr, 10)), shared(argv[5]));
#endif
	if (count > 2) return killed();
	auto* game = new CALifeStorageManager; std::vector<std::string> usual;
	for (int beside = 0; beside < 2; ++beside)
	{
		g_mt_save = beside; const std::string n = beside ? "b" : "a"; std::atomic<bool> go{ !beside };
		while_writing([&] { while (!go) std::this_thread::yield(); });
		clear(); int state = world[0], script = script_state;
		CALifeStorageManager::save_asked(); game->save(n.c_str(), true, true); CALifeStorageManager::when_saved(report);
		go_on(); CALifeStorageManager::poll_save(); // the game goes on while the disk is slow
		CHECK(!!s_job == !!beside && happened("shown") == !beside); go = true; frames_until_there();
		CHECK(holds(n, state, script) && !CALifeStorageManager::last_save_failed() && files() == size_t(beside ? 4 : 2) && !std::strcmp(g_last_saved_game, n.c_str()) && game->m_save_name == n + ".scop");
		if (!beside) { usual = events; } else { CHECK(events.size() == usual.size() && events.size() == 5); for (size_t i = 0; i < events.size() && i < usual.size(); ++i) CHECK(events[i].substr(0, 7) == usual[i].substr(0, 7)); }

		// it fails: the older save stays whole, the names go back, it is said so
		const int state2 = world[0], script2 = script_state; clear(); commit_error = 112; // as set by the disk: full
		CALifeStorageManager::save_asked(); game->save(n.c_str(), true, true); CALifeStorageManager::when_saved(report); if (beside) CHECK(s_job); frames_until_there(); commit_error = 0;
		CHECK(CALifeStorageManager::last_save_failed() && holds(n, state, script) && happened("shown: NOT saved") && happened("is NOT saved") && !happened("scripts after") && !happened("on the list") && files() == size_t(beside ? 4 : 2));
		CHECK(!std::strcmp(g_last_saved_game, n.c_str()) && game->m_save_name == n + ".scop");
		// the same with a name that is new: "load the last save" must not look for it
		commit_error = 112; game->save((n + "new").c_str(), true, true); frames_until_there(); commit_error = 0;
		CHECK(CALifeStorageManager::last_save_failed() && !std::strcmp(g_last_saved_game, n.c_str()) && game->m_save_name == n + ".scop" && files() == size_t(beside ? 4 : 2));

		// two in a row, and a look at the result at once: each waits
		go = !beside; clear(); std::thread disk([&] { std::this_thread::sleep_for(std::chrono::milliseconds(20)); go = true; });
		game->save(n.c_str(), true, true); go_on(); const int state3 = world[0], script3 = script_state;
		game->save((n + "2").c_str(), false, true); CHECK(holds(n, state2, script2)); go_on();
		CHECK(!CALifeStorageManager::last_save_failed() && !s_job && holds(n + "2", state3, script3) && holds(n, state2, script2) && game->m_save_name == n + ".scop"); disk.join();

		// two in a row under one name on a slow disk: the first is finished before the second touches its files
		{
			const size_t there = files(); go = !beside; std::thread slow([&] { std::this_thread::sleep_for(std::chrono::milliseconds(20)); go = true; });
			game->save(n.c_str(), true, true); go_on(); bool finished = false; scripts_do = [&] { finished = !s_job && !s_worker.running() && content(n + ".scoc").empty(); };
			const int state5 = world[0], script5 = script_state; game->save(n.c_str(), true, true); go_on(); frames_until_there(); slow.join();
			CHECK(finished && !CALifeStorageManager::last_save_failed() && holds(n, state5, script5) && files() == there);
		}

		// a script that failed, or none that wrote: never "saved", the older pair stays, also twice in a row, under a new name and at a level change
		for (int no_error = 0; no_error < 2; ++no_error)
		{
			const size_t there = files(); const std::string scop_before = content(n + ".scop"), scoc_before = content(n + ".scoc"); (no_error ? scripts_write : script_fails) = no_error == 0;
			for (const std::string& name : { n, n, n + "new", std::string("auto") })
			{
				go_on(); clear(); CALifeStorageManager::save_asked();
				if (name == "auto") game->save("auto"); else { game->save(name.c_str(), true, true); CALifeStorageManager::when_saved(report); frames_until_there(); CHECK(happened("shown: NOT saved")); }
				CHECK(CALifeStorageManager::last_save_failed() && !happened("shown: saved") && happened(no_error ? "is NOT saved, file" : "a script failed before") && (!no_error || happened("the scripts wrote no part of it")) && !happened("successfully"));
				CHECK(content(n + ".scop") == scop_before && content(n + ".scoc") == scoc_before && files() == there && game->m_save_name == n + ".scop" && !std::strcmp(g_last_saved_game, n.c_str()));
			}
			script_fails = false; scripts_write = true;
		}
		// a script that did not finish its part: a good save, but the player is told; and the next one is as usual
		for (int partly = 1; partly >= 0; --partly)
		{
			script_partly = partly; go_on(); clear(); const int state7 = world[0], script7 = script_state; game->save(n.c_str(), true, true); CALifeStorageManager::when_saved(report); frames_until_there();
			CHECK(holds(n, state7, script7) && happened(partly ? "shown: partly" : "shown: saved") && !CALifeStorageManager::last_save_failed() && CALifeStorageManager::last_save_partly() == !!partly);
		}

		// ids in the long form: the version is the one of the moment of the save, also if the first such id comes while the disk is slow
		for (u32 wide = 0; wide < 2; ++wide)
		{
			g_wide_ids_written = wide; version_now = wide ? ALIFE_VERSION_WIDE_IDS : ALIFE_VERSION; go = !beside; const int state6 = world[0], script6 = script_state;
			game->save(n.c_str(), true, true); go_on(); g_wide_ids_written = !wide; go = true; frames_until_there(); CHECK(holds(n, state6, script6)); g_wide_ids_written = 0; version_now = ALIFE_VERSION;
		}

		// refused (the player is dead, a wrong name): it counts as failed; and the next good one does not
		CALifeStorageManager::save_asked(); CHECK(CALifeStorageManager::last_save_failed()); game->save(n.c_str(), true, true); CHECK(!CALifeStorageManager::last_save_failed());
		// scripts save under another name while they are asked for their part: both saves are finished, listed and shown
		for (int level_change = 0; level_change < 2; ++level_change) for (int same_name = 0; same_name < 2; ++same_name)
		{
			go_on(); clear(); const size_t there = files(); const int state4 = world[0], script4 = script_state; const std::string other = same_name ? n : n + "other";
			scripts_do = [&] { CALifeStorageManager::save_asked(); game->save(other.c_str(), true, true); CALifeStorageManager::when_saved(report); };
			CALifeStorageManager::save_asked(); game->save(n.c_str(), true, !level_change); if (!level_change) CALifeStorageManager::when_saved(report); frames_until_there();
			size_t listed = 0, shown = 0; for (auto& e : events) { listed += e == "on the list"; shown += e == "shown: saved"; }
			CHECK(!CALifeStorageManager::last_save_failed() && !s_job && !s_report && holds(other, state4, script4) && holds(n, state4, script4) && listed == 2 && shown == size_t(2 - level_change));
			CHECK(files() == there + (same_name ? 0 : 2)); if (!same_name) { unlink((folder + other + ".scop").c_str()); unlink((folder + other + ".scoc").c_str()); }
		}
		// a level change asks for its own at once
		CALifeStorageManager::save_asked(); game->save("auto"); CHECK(!s_job && holds("auto", world[0], script_state)); unlink((folder + "auto.scop").c_str()); unlink((folder + "auto.scoc").c_str()); unlink((folder + n + "2.scop").c_str()); unlink((folder + n + "2.scoc").c_str());
	}
	{
		// the level goes while a save is on its way: it is written, but neither scripts nor the screen hear of it
		std::atomic<bool> go{ false }; while_writing([&] { while (!go) std::this_thread::yield(); }); clear(); const int state = world[0], script = script_state;
		game->save("b", true, true); CALifeStorageManager::when_saved(report); go_on(); std::thread disk([&] { std::this_thread::sleep_for(std::chrono::milliseconds(20)); go = true; });
		delete game; disk.join(); CHECK(holds("b", state, script) && !happened("shown") && !happened("scripts after") && !s_job && !*g_last_saved_game && !s_report);
	}
	for (int own = 0; own < 2; ++own)
	{
		// a crash while a save is on its way, on the thread that writes or on another while the disk hangs: the crash save must not wait for ever
		s_crashed = false; game = new CALifeStorageManager; static std::atomic<bool> go, crashed; static auto& left = *new std::vector<save_job*>; // a crash leaves the one on its way as it is
		 go = crashed = false; clear(); const int state = world[0], script = script_state;
		while_writing([own, game] { if (own) { while_writing(nullptr); const auto t = std::chrono::steady_clock::now(); CALifeStorageManager::before_crash_save(); CHECK(std::chrono::steady_clock::now() - t < std::chrono::seconds(3)); left.push_back(s_job); game->save("crash", true, true); crashed = true; } while (!go) std::this_thread::yield(); });
		if (own) { game->save("b", true, true); while (!crashed) std::this_thread::yield(); }
		else { game->save("b", true, true); const auto t = std::chrono::steady_clock::now(); CHECK(!s_worker.wait_a_while(30) && std::chrono::steady_clock::now() - t < std::chrono::seconds(3)); s_crashed = true; left.push_back(s_job); while_writing(nullptr); game->save("crash", true, true); }
		CHECK(holds("crash", state, script) && !s_job); go = true; s_worker.wait(); CHECK(holds("b", state, script));
		s_crashed = false; delete game; unlink((folder + "crash.scop").c_str()); unlink((folder + "crash.scoc").c_str());
	}
	{ // a crash elsewhere while the disk is only slow: the save on its way is finished first
		game = new CALifeStorageManager; const int state = world[0], script = script_state; while_writing([] { std::this_thread::sleep_for(std::chrono::milliseconds(50)); });
		game->save("b", true, true); CALifeStorageManager::before_crash_save(); CHECK(!s_worker.running() && holds("b", state, script)); while_writing(nullptr); s_worker.wait(); s_crashed = false; delete game;
	}
	std::printf(bad ? "save_command: FAILED\n" : "save_command: passed\n");
	return bad != 0;
}
