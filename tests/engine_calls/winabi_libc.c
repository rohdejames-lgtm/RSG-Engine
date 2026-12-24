// What stands between code built with -mabi=ms and libc (winabi.sh): ms_<name> for every function of libc it uses.
#define _GNU_SOURCE
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#define MS __attribute__((ms_abi))

MS void *ms_calloc(size_t n, size_t s) { return calloc(n, s); }
MS void ms_free(void *p) { free(p); }
MS void *ms_memcpy(void *d, const void *s, size_t n) { return memcpy(d, s, n); }
MS void *ms_memmove(void *d, const void *s, size_t n) { return memmove(d, s, n); }
MS void *ms_memset(void *d, int c, size_t n) { return memset(d, c, n); }
MS int ms_memcmp(const void *a, const void *b, size_t n) { return memcmp(a, b, n); }
MS void *ms_memchr(const void *a, int c, size_t n) { return memchr(a, c, n); }
MS size_t ms_strlen(const char *s) { return strlen(s); }
MS int ms_strcmp(const char *a, const char *b) { return strcmp(a, b); }
MS int ms_strncmp(const char *a, const char *b, size_t n) { return strncmp(a, b, n); }
MS char *ms_strcpy(char *d, const char *s) { return strcpy(d, s); }
MS char *ms_strncpy(char *d, const char *s, size_t n) { return strncpy(d, s, n); }
MS char *ms_strchr(const char *s, int c) { return strchr(s, c); }
MS char *ms_strrchr(const char *s, int c) { return strrchr(s, c); }
MS char *ms_strstr(const char *a, const char *b) { return strstr(a, b); }
MS char *ms_strpbrk(const char *a, const char *b) { return strpbrk(a, b); }
MS char *ms_getenv(const char *s) { return getenv(s); }
MS double ms_floor(double x) { return floor(x); }
MS double ms_log(double x) { return log(x); }
MS double ms_ldexp(double x, int e) { return ldexp(x, e); }
MS clock_t ms_clock(void) { return clock(); }
MS time_t ms_time(time_t *t) { return time(t); }
MS int *ms___errno_location(void) { return __errno_location(); }
MS void ms_exit(int c) { fprintf(stderr, "winabi: exit(%d)\n", c); _exit(c ? c : 1); }
MS void *ms_mmap(void *a, size_t n, int p, int f, int fd, off_t o) { return mmap(a, n, p, f, fd, o); }
MS int ms_munmap(void *a, size_t n) { return munmap(a, n); }
MS int ms_mprotect(void *a, size_t n, int p) { return mprotect(a, n, p); }
MS void *ms_mremap(void *a, size_t o, size_t n, int f) { return mremap(a, o, n, f); }
MS int ms___cxa_guard_acquire(char *g) { return !*g; }
MS void ms___cxa_guard_release(char *g) { *g = 1; }

static int format(char *out, size_t size, const char *f, __builtin_ms_va_list v)
{
	size_t n = 0;
	char spec[32], piece[600];
	while (*f)
	{
		int len;
		if (*f != '%' || f[1] == '%')
		{
			piece[0] = *f; piece[1] = 0; len = 1;
			f += *f == '%' ? 2 : 1;
		}
		else
		{
			size_t s = 0;
			int wide = 0;
			do spec[s++] = *f++; while (s < sizeof(spec) - 1 && !isalpha((unsigned char)*f));
			while (*f == 'l') wide = 1, spec[s++] = *f++;
			const char c = spec[s++] = *f++;
			spec[s] = 0;
			if (strchr(spec, '*')) abort();
			if (strchr("eEfgGaA", c)) len = snprintf(piece, sizeof(piece), spec, __builtin_va_arg(v, double));
			else if (strchr("sp", c)) len = snprintf(piece, sizeof(piece), spec, __builtin_va_arg(v, void *));
			else if (strchr("diuxXoc", c)) len = wide ? snprintf(piece, sizeof(piece), spec, __builtin_va_arg(v, long)) : snprintf(piece, sizeof(piece), spec, __builtin_va_arg(v, int));
			else abort();
			if (len >= (int)sizeof(piece)) len = sizeof(piece) - 1;
		}
		for (int i = 0; i < len; i++, n++)
			if (n + 1 < size) out[n] = piece[i];
	}
	if (size) out[n < size ? n : size - 1] = 0;
	return (int)n;
}
MS int ms_sprintf(char *out, const char *f, ...) { __builtin_ms_va_list v; __builtin_ms_va_start(v, f); int n = format(out, (size_t)1 << 30, f, v); __builtin_ms_va_end(v); return n; }
MS int ms_snprintf(char *out, size_t size, const char *f, ...) { __builtin_ms_va_list v; __builtin_ms_va_start(v, f); int n = format(out, size, f, v); __builtin_ms_va_end(v); return n; }

// Nothing here should come to these
#define NONE(name) void ms_##name(void) { fprintf(stderr, "winabi: " #name " is not there\n"); abort(); }
NONE(clearerr) NONE(close) NONE(cosh) NONE(sinh) NONE(tanh) NONE(difftime) NONE(dlclose) NONE(dlerror) NONE(dlopen) NONE(dlsym)
NONE(fclose) NONE(feof) NONE(ferror) NONE(fflush) NONE(fgets) NONE(fopen) NONE(fprintf) NONE(fputc) NONE(fputs) NONE(fread) NONE(fseeko)
NONE(ftello) NONE(fwrite) NONE(getc) NONE(gmtime_r) NONE(__isoc23_fscanf) NONE(__isoc23_strtoul) NONE(localtime_r) NONE(mkstemp)
NONE(mktime) NONE(pclose) NONE(popen) NONE(putc) NONE(putchar) NONE(remove) NONE(rename) NONE(setitimer) NONE(setlocale) NONE(setvbuf) NONE(sigaction)
NONE(sigemptyset) NONE(strerror) NONE(strftime) NONE(system) NONE(tmpfile) NONE(ungetc)
void lj_err_unwind_dwarf(void) { abort(); }

// lua_pcall that saves every register a function has to keep
__asm__(
	".globl winabi_pcall\nwinabi_pcall:\n"
	"push %rbx\npush %rbp\npush %rsi\npush %rdi\npush %r12\npush %r13\npush %r14\npush %r15\nsub $200, %rsp\n"
	"movaps %xmm6, 32(%rsp)\nmovaps %xmm7, 48(%rsp)\nmovaps %xmm8, 64(%rsp)\nmovaps %xmm9, 80(%rsp)\nmovaps %xmm10, 96(%rsp)\n"
	"movaps %xmm11, 112(%rsp)\nmovaps %xmm12, 128(%rsp)\nmovaps %xmm13, 144(%rsp)\nmovaps %xmm14, 160(%rsp)\nmovaps %xmm15, 176(%rsp)\n"
	"call lua_pcall\n"
	"movaps 32(%rsp), %xmm6\nmovaps 48(%rsp), %xmm7\nmovaps 64(%rsp), %xmm8\nmovaps 80(%rsp), %xmm9\nmovaps 96(%rsp), %xmm10\n"
	"movaps 112(%rsp), %xmm11\nmovaps 128(%rsp), %xmm12\nmovaps 144(%rsp), %xmm13\nmovaps 160(%rsp), %xmm14\nmovaps 176(%rsp), %xmm15\n"
	"add $200, %rsp\npop %r15\npop %r14\npop %r13\npop %r12\npop %rdi\npop %rsi\npop %rbp\npop %rbx\nret\n");

MS int winabi_selftest(char (*message)[512]);
int main(void)
{
	char message[512];
	const int ok = winabi_selftest(&message);
	printf("selftest, Windows calling convention: %s\n", message);
	return !ok;
}
