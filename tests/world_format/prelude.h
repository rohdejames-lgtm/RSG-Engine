// What the engine's collision code needs beyond ../gpu_rays/stubs/stdafx.h
#pragma once
#include <bitset>
#include <chrono>
#include <math.h>
#include <memory>
#include <optional>
#include <stdint.h>
#include <unistd.h>
typedef int32_t s32;
typedef int16_t s16;
#include "stdafx.h"
#ifndef CALLOC_RAW
#define CALLOC_RAW(type, count) xr_alloc<type>(count)
#endif
#define xr_sprintf snprintf
#define _fileno fileno
#define _commit fsync
inline unsigned GetCurrentProcessId() { return unsigned(getpid()); }
template <class T> void xr_delete(T*& p) { delete p; p = nullptr; }
