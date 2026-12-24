// Leaving Lua frames on a copied stack, with stacks laid out like LuaJIT 2.0 on x64 Windows does it
#include "prof_unwind.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <initializer_list>

using namespace prof_unwind;

static int failed = 0;
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); ++failed; } } while (0)

static const uint64_t code = 0x140100000ull;
static bool is_code(uint64_t v) { return v >= code && v < code + 0x1000000; }

int main()
{
	const uint64_t low = 0x7ffe00012340ull; // where the stack "was"
	alignas(16) static uint8_t copy[16384];
	const stack_copy s = {low, sizeof(copy), copy};
	auto q = [&](size_t at) -> uint64_t& { return *reinterpret_cast<uint64_t*>(copy + at); };
	auto d = [&](size_t at) -> uint32_t& { return *reinterpret_cast<uint32_t*>(copy + at); };
	auto vm = [&](size_t at, uint64_t older, uint64_t ret)
	{
		q(at + vm_rbx) = 0xb0; q(at + vm_rsi) = 0x51; q(at + vm_rdi) = 0xd1;
		q(at + vm_rbp) = low + at + 512; // the caller uses a frame pointer
		q(at + vm_ret) = ret;
		d(at + vm_save_l) = 0x00451230;
		q(at + vm_save_cframe) = older;
	};

	// Compiled code called from the interpreter, itself called from Lua called from C
	const size_t outer = 8192, inner = 2048;
	vm(outer, 0, code + 0x2000);
	vm(inner, low + outer + 1 /* CFRAME_RESUME */, code + 0x1000);
	// Remains of an older frame among the spill slots: its link points down
	vm(inner - trace_save - 16 * 20, low + 64, code + 0x3000);
	// The saved xmm registers may hold anything
	for (size_t i = inner - trace_save + 32; i + 8 <= inner + 16; i += 8)
		q(i) = 0x3f8000003f800000ull;
	rewrite(s);
	CHECK(q(inner + vm_rbp) == uint64_t(copy) + inner + 512);
	CHECK(q(inner + vm_ret) == code + 0x1000);

	for (size_t spill : {size_t(0), size_t(16), size_t(16 * 40), size_t(1024)})
	{
		registers r = {};
		const uint64_t rsp = uint64_t(copy) + inner - trace_save - spill;
		CHECK(leave_lua(s, rsp + trace_save, r, is_code));
		CHECK(r.rip == code + 0x1000 && r.rsp == uint64_t(copy) + inner + vm_ret + 8);
		CHECK(r.rbx == 0xb0 && r.rsi == 0x51 && r.rdi == 0xd1 && r.rbp == uint64_t(copy) + inner + 512);
	}
	{
		// Interpreter: the frame is exactly at the stack pointer. In one of its helpers a return address lies below
		registers r = {};
		CHECK(leave_lua(s, uint64_t(copy) + outer, r, is_code) && r.rip == code + 0x2000);
		CHECK(leave_lua(s, uint64_t(copy) + outer - 8, r, is_code) && r.rip == code + 0x2000);
	}
	{
		// Nothing there, and the end of the copy
		registers r = {};
		CHECK(!leave_lua(s, uint64_t(copy) + outer + 16, r, is_code));
		CHECK(!leave_lua(s, uint64_t(copy) + sizeof(copy) - 32, r, is_code));
		CHECK(!leave_lua(s, uint64_t(copy) + sizeof(copy) + 32, r, is_code));
		CHECK(r.rip == 0);
	}
	// Random contents never lead outside of the copy (address sanitizer)
	srand(1);
	for (int n = 0; n < 2000; ++n)
	{
		for (size_t i = 0; i < sizeof(copy); i += 8)
			q(i) = rand() % 3 ? low + uint64_t(rand()) % (2 * sizeof(copy)) : rand() % 2 ? code + rand() % 4096 : uint64_t(rand());
		rewrite(s);
		registers r = {};
		if (leave_lua(s, uint64_t(copy) + rand() % (sizeof(copy) + 64), r, is_code))
			CHECK(s.copied(r.rsp - 1) && is_code(r.rip));
	}
	printf(failed ? "unwind: %d FAILED\n" : "unwind: ok\n", failed);
	return failed != 0;
}
