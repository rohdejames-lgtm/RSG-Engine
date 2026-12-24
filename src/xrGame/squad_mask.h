////////////////////////////////////////////////////////////////////////////
//	Module 		: squad_mask.h
//	Description : One mark for every member of a group. A mark is the place of the member in
//	              CAgentMemberManager::members(). As a u64 only 64 members had a mark of their own: member 64 got
//	              the mark of member 0 and both saw, heard and forgot for each other.
//	              Up to 64 members every operation gives what the u64 gave.
////////////////////////////////////////////////////////////////////////////

#pragma once

#include <type_traits>

class squad_mask
{
public:
	enum : unsigned { word_count = 4, bit_count = 64 * word_count };
	typedef unsigned long long word;

	squad_mask() = default;

	// As the conversion to u64: -1 is every mark, 0 none, any other value the marks of the first 64 members
	template <typename T, typename = std::enable_if_t<std::is_integral<T>::value>>
	squad_mask(T value)
	{
		m_words[0] = static_cast<word>(value);
		const word rest = is_negative(value, std::is_signed<T>()) ? ~word(0) : word(0);
		for (unsigned i = 1; i < word_count; ++i)
			m_words[i] = rest;
	}

	// The mark of the member at this place; none (never that of another member) if there are more members than marks
	static squad_mask of(size_t place)
	{
		squad_mask result(0);
		if (place < bit_count)
			result.m_words[place / 64] = word(1) << (place % 64);
		return result;
	}

	explicit operator bool() const
	{
		word any = 0;
		for (unsigned i = 0; i < word_count; ++i)
			any |= m_words[i];
		return any != 0;
	}

	squad_mask& operator&=(const squad_mask& other)
	{
		for (unsigned i = 0; i < word_count; ++i)
			m_words[i] &= other.m_words[i];
		return *this;
	}

	squad_mask& operator|=(const squad_mask& other)
	{
		for (unsigned i = 0; i < word_count; ++i)
			m_words[i] |= other.m_words[i];
		return *this;
	}

	squad_mask& operator^=(const squad_mask& other)
	{
		for (unsigned i = 0; i < word_count; ++i)
			m_words[i] ^= other.m_words[i];
		return *this;
	}

	squad_mask operator~() const
	{
		squad_mask result;
		for (unsigned i = 0; i < word_count; ++i)
			result.m_words[i] = ~m_words[i];
		return result;
	}

	friend squad_mask operator&(squad_mask a, const squad_mask& b) { return a &= b; }
	friend squad_mask operator|(squad_mask a, const squad_mask& b) { return a |= b; }
	friend squad_mask operator^(squad_mask a, const squad_mask& b) { return a ^= b; }

	friend bool operator==(const squad_mask& a, const squad_mask& b)
	{
		word other = 0;
		for (unsigned i = 0; i < word_count; ++i)
			other |= a.m_words[i] ^ b.m_words[i];
		return other == 0;
	}

	friend bool operator!=(const squad_mask& a, const squad_mask& b) { return !(a == b); }

	// How many marks are set
	unsigned count() const
	{
		unsigned result = 0;
		for (unsigned i = 0; i < word_count; ++i)
			result += count(m_words[i]);
		return result;
	}

	// The place of the first mark, bit_count if there is none
	unsigned first() const
	{
		for (unsigned i = 0; i < word_count; ++i)
			if (m_words[i])
				return 64 * i + count((m_words[i] & (~m_words[i] + 1)) - 1);
		return bit_count;
	}

	// The first mark alone, and the marks without it: for (mask J = ...; J; J.drop_first()) K = J.first_mark();
	squad_mask first_mark() const { return of(first()); }

	void drop_first()
	{
		for (unsigned i = 0; i < word_count; ++i)
			if (m_words[i])
			{
				m_words[i] &= m_words[i] - 1;
				return;
			}
	}

	// The member at this place leaves a group of so many members: its mark goes, those of the members behind it move up.
	// A mark for a member who is not there yet counts too ("everybody knows"); with up to 64 members the last of the
	// first 64 marks becomes free, as it did when there were no more
	void close_gap(size_t place, size_t members)
	{
		if (place >= bit_count)
			return;
		const unsigned from = unsigned(place / 64);
		const word below = (word(1) << (place % 64)) - 1;
		for (unsigned i = from; i < word_count; ++i)
		{
			const word next = (i + 1 < word_count) ? m_words[i + 1] << 63 : 0;
			const word moved = (m_words[i] >> 1) | next;
			m_words[i] = (i == from) ? (m_words[i] & below) | (moved & ~below) : moved;
		}
		if (members <= 64)
			m_words[0] &= ~(word(1) << 63);
	}

	// The marks of the first 64 members: what a save file holds
	word low() const { return m_words[0]; }

private:
	template <typename T>
	static bool is_negative(T value, std::true_type) { return value < 0; }
	template <typename T>
	static bool is_negative(T, std::false_type) { return false; }

	static unsigned count(word b)
	{
		b = b - ((b >> 1) & 0x5555555555555555ull);
		b = (b & 0x3333333333333333ull) + ((b >> 2) & 0x3333333333333333ull);
		b = (b + (b >> 4)) & 0x0f0f0f0f0f0f0f0full;
		return unsigned((b * 0x0101010101010101ull) >> 56);
	}

	word m_words[word_count];
};
