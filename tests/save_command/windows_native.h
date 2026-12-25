#pragma once
// In place of ../safe_save/windows_files.h when the test itself runs on Windows: the real functions, and a flush that can fail
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <io.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
typedef unsigned u32;
static int commit_error = 0;
static int test_commit(int file) { if (!commit_error) return _commit(file); _doserrno = commit_error; return -1; }
#define _commit test_commit
#define strncpy_s test_strncpy_s
#include "disk_files.h"
