#pragma once
// What ShaderSourceCRC.cpp uses of the engine
#include <cctype>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>

typedef uint32_t u32;
typedef uint64_t u64;
typedef const char* LPCSTR;
typedef char* LPSTR;
typedef char string4096[4096];
typedef char string_path[520];
typedef std::string xr_string;
template <class T> using xr_vector = std::vector<T>;
#define XRCORE_API
#define CopyMemory memcpy

namespace CPU { inline u64 QPC() { return 0; } }

struct IReader
{
	std::string text;
	void* pointer() { return &text[0]; }
	int length() { return int(text.size()); }
};

struct files
{
	std::map<std::string, std::string> all;
	unsigned opened = 0, closed = 0;
	IReader* r_open(LPCSTR, LPCSTR name)
	{
		const auto f = all.find(name);
		if (f == all.end())
			return nullptr;
		++opened;
		return new IReader{f->second};
	}
	void r_close(IReader*& reader) { ++closed; delete reader; reader = nullptr; }
};
extern files FS;
extern std::string messages;

inline void Msg(LPCSTR format, ...)
{
	char line[1024];
	va_list list;
	va_start(list, format);
	vsnprintf(line, sizeof(line), format, list);
	va_end(list);
	messages += line;
	messages += '\n';
}

template <size_t N> void xr_strcpy(char (&to)[N], LPCSTR from) { snprintf(to, N, "%s", from); }
inline int xr_strcmp(LPCSTR a, LPCSTR b) { return strcmp(a, b); }
inline void xr_strlwr(LPSTR s) { for (; *s; ++s) *s = char(tolower((unsigned char)*s)); }
inline void strconcat(size_t size, LPSTR to, LPCSTR a, LPCSTR b) { snprintf(to, size, "%s%s", a, b); }

inline LPSTR _Trim(LPSTR s)
{
	LPSTR from = s;
	while (*from && (unsigned char)*from <= ' ') ++from;
	size_t length = strlen(from);
	while (length && (unsigned char)from[length - 1] <= ' ') --length;
	memmove(s, from, length);
	s[length] = 0;
	return s;
}

// The part between separators number "index" and the next one, empty if there is none
template <size_t N> LPSTR _GetItem(LPCSTR src, int index, char (&dst)[N], char separator)
{
	while (index && *src)
		if (*src++ == separator)
			--index;
	size_t n = 0;
	while (*src && *src != separator && n + 1 < N)
		dst[n++] = *src++;
	dst[n] = 0;
	return dst;
}

inline u32 crc32(const void* data, u32 size, u32 crc)
{
	const unsigned char* p = static_cast<const unsigned char*>(data);
	crc = ~crc;
	while (size--)
	{
		crc ^= *p++;
		for (int i = 0; i < 8; ++i)
			crc = crc >> 1 ^ (crc & 1 ? 0xedb88320u : 0);
	}
	return ~crc;
}
