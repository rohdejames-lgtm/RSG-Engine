#pragma once
// near_texts: the last texts somebody asked about, found by where they lie in memory. A name in a script is one string of
// the script engine that stays where it is, so the same name comes from the same address again and again. The address only
// says where to look; the text is always compared, so another text at an old address is never taken for the first one.
// One table for each thread. The remembered texts must live as long as the table, or the owner calls clear().
// Engine-free: tests/near_texts.
#include <cstdint>
#include <cstring>

template <typename Value, unsigned bits>
struct near_texts
{
	struct entry
	{
		const char* address; // the text that was asked about, may be gone or changed
		const char* text; // the same text in the memory of its owner
		Value value;
	};
	entry entries[size_t(1) << bits]; // all zero = empty

	static size_t place(const char* address)
	{
		return size_t((std::uint64_t(reinterpret_cast<std::uintptr_t>(address)) * 0x9E3779B97F4A7C15ull) >> (64 - bits));
	}

	// Value() if this text was not asked about from this address lately. address is not null
	Value find(const char* address) const
	{
		const entry& e = entries[place(address)];
		return e.address == address && !std::strcmp(e.text, address) ? e.value : Value();
	}

	void keep(const char* address, const char* text, Value value)
	{
		entry& e = entries[place(address)];
		e.address = address;
		e.text = text;
		e.value = value;
	}

	void clear() { std::memset(entries, 0, sizeof(entries)); }
};
