// ShaderSourceCRC.cpp, now and before: the same sum for every set of files without a circle; a circle ends
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <random>
#include <string>
typedef uint32_t u32; typedef const char* LPCSTR; typedef char string4096[4096]; typedef char string_path[1040];
#define CopyMemory memcpy
#define CHECK(x) do { if (!(x)) { std::printf("FAILED %s:%d %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)
static std::map<std::string, std::string> files; static int opened = 0, closed = 0, missing = 0;
struct IReader { const std::string* s; const void* pointer() const { return s->data(); } int length() const { return int(s->size()); } };
static struct { IReader* r_open(LPCSTR, LPCSTR name) { auto i = files.find(name); if (i == files.end()) return nullptr; ++opened; return new IReader{&i->second}; } void r_close(IReader*& r) { ++closed; delete r; r = nullptr; } } FS;
template <class... A> void Msg(A...) { ++missing; }
static void strconcat(int, char* to, LPCSTR a, LPCSTR b) { std::strcpy(to, a); std::strcat(to, b); }
static void xr_strcpy(char* to, LPCSTR from) { std::strcpy(to, from); }
static int xr_strcmp(LPCSTR a, LPCSTR b) { return std::strcmp(a, b); }
static void xr_strlwr(char* s) { for (; *s; ++s) *s = char(std::tolower(*s)); }
static void _Trim(char* s) { std::string t = s; const auto a = t.find_first_not_of(" \t"), b = t.find_last_not_of(" \t"); t = a == t.npos ? "" : t.substr(a, b - a + 1); std::strcpy(s, t.c_str()); }
static LPCSTR _GetItem(LPCSTR s, int n, char* to, char separator) { std::string t = s; size_t a = 0; while (n--) { a = t.find(separator, a); if (a == t.npos) return nullptr; ++a; } t = t.substr(a, t.find(separator, a) - a); std::strcpy(to, t.c_str()); return to; }
#include <mutex>
#include <vector>
typedef uint64_t u64; typedef std::string xr_string; template <class T> using xr_vector = std::vector<T>;
namespace CPU { static u64 QPC() { return 0; } }
namespace load_times { static u32 running() { return 0; } static void sum(LPCSTR, u64) {} }
static u32 crc32(const void* p, u32 n, u32 crc) { for (u32 i = 0; i < n; ++i) crc = crc * 16777619u ^ ((const unsigned char*)p)[i]; return crc + 1; }
namespace now {
#include "crc.inc"
}
namespace before {
#include "crc_old.inc"
}
int main()
{
	std::mt19937 g(5); int same = 0;
	for (int round = 0; round < 400; ++round)
	{
		files.clear(); const int n = 1 + g() % 9;
		for (int i = 0; i < n; ++i) { std::string s = "float a" + std::to_string(g()) + ";\r\n"; for (int k = g() % 4; k--;) { const int to = i + 1 + g() % 4; s += "\t#include \"" + std::string(g() % 2 ? "F" : "f") + std::to_string(to) + ".h\"\n// text\n"; } files[(g() % 3 ? "r3\\f" : "f") + std::to_string(i) + ".h"] = s; }
		const std::string& top = files.begin()->second; missing = 0; const u32 a = before::getShaderSourceCrc32(top.data(), u32(top.size()), "r3\\"); const int m = missing; missing = 0;
		CHECK(now::getShaderSourceCrc32(top.data(), u32(top.size()), "r3\\") == a && missing == m); ++same;
	}
	files.clear(); files["r3\\a.h"] = "x\n#include \"a.h\"\ny\n"; files["b.h"] = "#include \"C.h\"\n"; files["r3\\c.h"] = "#include \"b.h\"\n#include \"a.h\"\n";
	for (LPCSTR top : {"#include \"a.h\"\n", "#include \"b.h\"\n#include \"b.h\"\n"}) { const u32 a = now::getShaderSourceCrc32(top, u32(std::strlen(top)), "r3\\"); CHECK(a == now::getShaderSourceCrc32(top, u32(std::strlen(top)), "r3\\")); }
	const std::string top = "#include \"a.h\"\n"; const u32 a = now::getShaderSourceCrc32(top.data(), u32(top.size()), "r3\\"); files["r3\\a.h"] += "z\n"; CHECK(a != now::getShaderSourceCrc32(top.data(), u32(top.size()), "r3\\"));
	CHECK(opened == closed); std::printf("shader sums: %d sets of files as before, files that include themselves end\n", same);
}
