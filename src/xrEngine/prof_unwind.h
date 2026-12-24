#pragma once

// The part of the sampling profiler that works on a copied stack. No Windows calls, tested by tests/prof

#include <cstdint>
#include <cstddef>

namespace prof_unwind
{
	// A copy of [low, low + size) of a thread's stack. copy has the same offset inside 16 bytes as low
	struct stack_copy
	{
		uint64_t low;
		uint64_t size;
		uint8_t* copy;

		bool original(uint64_t v) const { return v - low < size; }
		bool copied(uint64_t v) const { return v - uint64_t(copy) < size; }
		uint64_t moved(uint64_t v) const { return original(v) ? v - low + uint64_t(copy) : v; }
	};

	// Turns everything that looks like a pointer into the original stack into one into the copy, so that
	// saved frame pointers lead to the copy. The same way as Chromium's stack sampling profiler does it
	inline void rewrite(const stack_copy& s)
	{
		uint64_t* const p = reinterpret_cast<uint64_t*>(s.copy);
		for (size_t i = 0, n = size_t(s.size / 8); i < n; ++i)
			p[i] = s.moved(p[i]);
	}

	struct registers
	{
		uint64_t rip, rsp, rbx, rbp, rsi, rdi;
	};

	// LuaJIT 2.0 for x64 Windows (vm_x86.dasc, "x64/Windows stack layout"): offsets from the VM's stack pointer
	enum : uint32_t
	{
		vm_rbx = 5 * 8,
		vm_rsi = 6 * 8,
		vm_rdi = 7 * 8,
		vm_rbp = 8 * 8,
		vm_ret = 9 * 8,
		vm_save_l = 24 * 4,
		vm_save_cframe = 13 * 8,
		vm_size = 14 * 8,
		// BC_JLOOP makes room for xmm7..xmm15 and the callee's area before it enters a trace
		trace_save = 9 * 16 + 4 * 8,
		// ... and a trace takes at most 256 spill slots of 4 bytes more, side traces add to their root
		trace_spill = 4096,
	};

	// Compiled Lua code has no unwind data, and the VM's own holds only while no trace is entered or left.
	// Both run on the frame that the VM made when C called it, so that frame is looked for upwards from 'from':
	// a Lua state (below 4 GB), a link to an older VM frame or none, and a return address into real code.
	// On success r is the state of the C function that called the VM.
	template <typename IsCode>
	inline bool leave_lua(const stack_copy& s, uint64_t from, registers& r, IsCode is_code)
	{
		uint64_t at = (from + 15) & ~uint64_t(15);
		const uint64_t last = at + trace_spill;
		for (; at <= last && s.copied(at) && s.copied(at + vm_size - 1); at += 16)
		{
			const uint8_t* const f = reinterpret_cast<const uint8_t*>(at);
			const uint32_t l = *reinterpret_cast<const uint32_t*>(f + vm_save_l);
			if (l < 0x10000 || (l & 7))
				continue;
			const uint64_t older = *reinterpret_cast<const uint64_t*>(f + vm_save_cframe) & ~uint64_t(7);
			if (older && !(s.copied(older) && older > at))
				continue;
			const uint64_t ret = *reinterpret_cast<const uint64_t*>(f + vm_ret);
			if (!is_code(ret))
				continue;
			r.rbx = *reinterpret_cast<const uint64_t*>(f + vm_rbx);
			r.rsi = *reinterpret_cast<const uint64_t*>(f + vm_rsi);
			r.rdi = *reinterpret_cast<const uint64_t*>(f + vm_rdi);
			r.rbp = *reinterpret_cast<const uint64_t*>(f + vm_rbp);
			r.rip = ret;
			r.rsp = at + vm_ret + 8;
			return true;
		}
		return false;
	}
}
