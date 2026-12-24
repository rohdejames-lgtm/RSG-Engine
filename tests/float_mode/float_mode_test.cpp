#include <cstdio>
#include <cstdint>
#include <xmmintrin.h>

typedef uint16_t u16;
#define XRCORE_API

// _control87 of the x64 runtime: the precision is ignored, the rounding bits go to MXCSR
enum { MCW_PC = 0x30000, MCW_RC = 0x300, _PC_64 = 0, _PC_53 = 0x10000, _RC_NEAR = 0, _RC_CHOP = 0x300 };
static unsigned _control87(unsigned value, unsigned mask)
{
	if (mask & MCW_RC)
		_mm_setcsr((_mm_getcsr() & ~0x6000u) | ((value & MCW_RC) == _RC_CHOP ? 0x6000u : 0u));
	return 0;
}

#include "math_part.h"

static void old_mode()
{
	_control87(_PC_64, MCW_PC);
	_control87(_RC_NEAR, MCW_RC);
}

int main()
{
	const unsigned saved = _mm_getcsr();
	unsigned tried = 0, wrong = 0;
	// Every rounding mode with every state of the other bits: flush to zero, denormals, masks and flags
	for (unsigned bits = 0; bits < 0x10000; ++bits)
	{
		const unsigned start = bits | 0x1f80; // exceptions stay masked
		_mm_setcsr(start);
		old_mode();
		const unsigned before = _mm_getcsr();
		_mm_setcsr(start);
		FPU::m24r();
		const unsigned first = _mm_getcsr();
		_mm_setcsr(start);
		FPU::m64r();
		const unsigned second = _mm_getcsr();
		_mm_setcsr(saved);
		++tried;
		wrong += (first != before) || (second != before);
	}
	FPU::m24();
	wrong += (_mm_getcsr() & 0x6000) != 0x6000;
	FPU::m24r();
	wrong += (_mm_getcsr() & 0x6000) != 0;
	_mm_setcsr(saved);
	printf("float_mode: %u states, %u wrong\n", tried, wrong);
	return wrong ? 1 : 0;
}
