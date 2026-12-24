#pragma once
// Everything a function may change on Windows x64: the volatile registers and the 32 bytes above its return address,
// which belong to it. A frame pointer is there because of __builtin_frame_address.
#define winabi_clobber() \
	do { \
		unsigned long long* const frame_ = (unsigned long long*)__builtin_frame_address(0); \
		static_assert(sizeof(void*) == 8, ""); \
		winabi_spoil(frame_ + 2); \
	} while (0)
static inline __attribute__((always_inline)) void winabi_spoil(unsigned long long* home)
{
	for (int i = 0; i < 4; ++i)
		((volatile unsigned long long*)home)[i] = 0xDEADBEEFDEADBEEFull;
	__asm__ volatile(
		"mov $0x5A5A5A5A5A5A5A5A, %%rax\n\tmov %%rax, %%rcx\n\tmov %%rax, %%rdx\n\tmov %%rax, %%r8\n\tmov %%rax, %%r9\n\t"
		"mov %%rax, %%r10\n\tmov %%rax, %%r11\n\t"
		"movq %%rax, %%xmm0\n\tmovq %%rax, %%xmm1\n\tmovq %%rax, %%xmm2\n\tmovq %%rax, %%xmm3\n\tmovq %%rax, %%xmm4\n\tmovq %%rax, %%xmm5"
		::: "rax", "rcx", "rdx", "r8", "r9", "r10", "r11", "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "memory");
}
