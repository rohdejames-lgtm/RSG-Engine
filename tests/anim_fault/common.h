// The few engine names that the extracted functions use
#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int BOOL;
typedef const char* LPCSTR;
typedef void* LPVOID;
#define TRUE 1
#define FALSE 0
#define IC inline
#define ICF inline
#define VERIFY(x) ((void)0)
#define NODEFAULT __builtin_unreachable()
#define DEBUG_INFO 0

template <class... T> void Msg(const char* format, T... values)
{
	printf(format, values...);
	printf("\n");
}

#define CHECK(x) \
	do \
	{ \
		if (!(x)) \
		{ \
			printf("FAIL line %d: %s\n", __LINE__, #x); \
			exit(1); \
		} \
	} while (0)
