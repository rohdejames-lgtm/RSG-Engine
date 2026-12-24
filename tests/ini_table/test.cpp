// Relation tables (ini_table_loader.h): many threads ask at the same moment, right after the table was cleared.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <thread>
#include <atomic>
#include <vector>
typedef const char* LPCSTR; typedef unsigned short u16; typedef char string64[64];
#define NULL_ 0
#define VERIFY(x)
#define R_ASSERT3(x, a, b) do { if (!(x)) { puts(a); abort(); } } while (0)
#define STATIC_CHECK(x, m)
#define NODEFAULT abort()
#define DEBUG_INFO 0
#define type_max(T) std::numeric_limits<typename T>::max()
struct { template <class... A> void fatal(A...) { abort(); } } Debug;
template <class T> using xr_vector = std::vector<T>;
static std::atomic<int> live{0};
template <class T> T* xr_new() { ++live; return new T(); }
template <class T> void xr_delete(T*& p) { if (p) --live; delete p; p = nullptr; }
const int N = 24;
struct CInifile {
	struct Item { std::string first; const std::string* second; };
	struct Sect { std::vector<Item> Data; };
	typedef std::vector<Item>::const_iterator SectCIt;
	Sect s; std::vector<std::string> rows;
	CInifile() { rows.resize(N); for (int i = 0; i < N; ++i) for (int j = 0; j < N; ++j) rows[i] += (j ? "," : "") + std::to_string(i * 100 + j);
		for (int i = 0; i < N; ++i) s.Data.push_back({std::to_string(i), &rows[i]}); }
	const Sect& r_section(LPCSTR) const { return s; }
} settings, *pSettings = &settings;
struct Text { const std::string* p; const char* operator*() const { return p->c_str(); } };
LPCSTR _GetItem(char const* src, int n, char* out) { while (n--) src = strchr(src, ',') + 1; size_t k = strcspn(src, ","); memcpy(out, src, k); out[k] = 0; return out; }
LPCSTR _GetItem(const std::string& src, int n, char* out) { return _GetItem(src.c_str(), n, out); }
#include "ini_table_loader.h"
struct Ids { typedef int index_type; static int GetMaxIndex() { return N - 1; } static int IdToIndex(const std::string& s, int) { return atoi(s.c_str()); } };
static CIni_Table<int, Ids> table;
int main(int argc, char** argv)
{
	const int rounds = atoi(argv[1]), threads = 8;
	table.set_table_params("t");
	std::atomic<int> go{0}, done{0}; std::atomic<long> bad{0}; std::atomic<bool> stop{false};
	std::vector<std::thread> t;
	for (int k = 0; k < threads; ++k) t.emplace_back([&, k] {
		for (int r = 1; r <= rounds; ++r) {
			while (go.load() < r) if (stop) return; else std::this_thread::yield();
			for (int i = N; i--;) { const auto& all = table.table(); // the last row is filled last
				if ((int)all.size() != N || (int)all[i].size() != N || all[i][k] != i * 100 + k) { ++bad; break; } }
			++done;
		} });
	for (int r = 1; r <= rounds; ++r) { table.clear(); done = 0; go = r; while (done.load() < threads) std::this_thread::yield(); }
	stop = true; for (auto& x : t) x.join();
	table.clear();
	printf("%d rounds, %d threads: %ld wrong answers, %d tables left over\n", rounds, threads, bad.load(), live.load());
	return bad || live;
}
