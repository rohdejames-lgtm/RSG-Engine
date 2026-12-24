#pragma once
// What the first part of a crash report needs, without heap, locks or large locals: it is written when the heap is
// destroyed or the stack is full. No engine or Windows headers here, tests/crash_report builds it with g++.

// The innermost and the outermost frames of a stack of any depth. An endless recursion fills the middle
struct crash_frames
{
	enum : unsigned { first_max = 64, last_max = 64 };

	unsigned long long first[first_max];
	unsigned long long last[last_max];
	unsigned count;

	void add(unsigned long long address)
	{
		if (count < first_max)
			first[count] = address;
		else
			last[(count - first_max) % last_max] = address;
		++count;
	}

	unsigned skipped() const { return count > first_max + last_max ? count - first_max - last_max : 0; }
	unsigned kept() const { return count - skipped(); }

	// index below kept(). number: which frame of the stack that is
	unsigned long long get(unsigned index, unsigned& number) const
	{
		number = index < first_max ? index : index + skipped();
		return index < first_max ? first[index] : last[(number - first_max) % last_max];
	}
};

// Text that is cut at its end instead of overflowing
struct crash_text
{
	enum : unsigned { size_max = 1024 };

	char data[size_max];
	unsigned size;

	void clear() { size = 0; }

	crash_text& add(const char* s)
	{
		while (s && *s && size < size_max)
			data[size++] = *s++;
		return *this;
	}

	crash_text& number(unsigned long long value, unsigned base = 10, unsigned digits = 1)
	{
		char reversed[64];
		unsigned n = 0;
		for (; n < sizeof(reversed) && (value || n < digits); value /= base)
			reversed[n++] = "0123456789abcdef"[value % base];
		while (n && size < size_max)
			data[size++] = reversed[--n];
		return *this;
	}

	crash_text& hex(unsigned long long value, unsigned digits = 1) { return add("0x").number(value, 16, digits); }
};
