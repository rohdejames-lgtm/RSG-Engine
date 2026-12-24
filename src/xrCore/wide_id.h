#pragma once
// Ids of game objects, spawn templates and game graph vertices. They used to be u16; now they go up to
// xr_wide_id_max. 65535 stays the invalid value and is never a real id, so scripts that compare with it
// keep working. See docs/object-ids.md.
//
// The type is distinct on purpose: it does not turn into u16 (or s16, u8, s8, bool), is not made from one and is
// not compared with one. A place that still keeps such an id in 16 bits does not compile.
//
// In packets, saves and spawn files an id is still the two bytes it always was. Only an id that does not
// fit is written as an escape: u16 0xFFFE, then u32 (0xA5A << 20 | id). Use w_id/r_id of the stream.

#include <functional>
#include <type_traits>

constexpr unsigned int xr_wide_id_invalid = 0xFFFF;
constexpr unsigned int xr_wide_id_escape = 0xFFFE; // written before an id that needs more than 16 bits
constexpr unsigned int xr_wide_id_bits = 20;
constexpr unsigned int xr_wide_id_max = (1u << xr_wide_id_bits) - 1;
constexpr unsigned int xr_wide_id_mark = 0xA5Au << xr_wide_id_bits;

constexpr bool xr_wide_id_needs_escape(unsigned int value)
{
	return value == xr_wide_id_escape || value > xr_wide_id_invalid;
}

// What follows the escape. False: it was no escape but the plain value 65534 of an old file.
constexpr bool xr_wide_id_unmark(unsigned int marked, unsigned int& value)
{
	if ((marked & ~xr_wide_id_max) != xr_wide_id_mark || !xr_wide_id_needs_escape(marked & xr_wide_id_max))
		return false;
	value = marked & xr_wide_id_max;
	return true;
}

template <typename Tag>
class xr_wide_id
{
	unsigned int m_value;

	template <typename T>
	using if_wide = std::enable_if_t<(std::is_integral_v<T> || std::is_enum_v<T>) && (sizeof(T) >= 4), int>;
	template <typename T>
	using if_narrow = std::enable_if_t<std::is_integral_v<T> && (sizeof(T) < 4), int>;

public:
	typedef double luabind_number; // luabind passes it as a number, see luabind/detail/policy.hpp

	// Never garbage: a 16-bit id without a value was always one that fits, of 32 bits it can be beyond the largest one.
	// 0 as in xr_map::operator[] or resize() on a u16, not the invalid id, so that such code goes on as before
	constexpr xr_wide_id() : m_value(0) {}

	// A value of 32 bits or more loses nothing. -1 in any type is the invalid id
	template <typename T, if_wide<T> = 0>
	constexpr xr_wide_id(T value)
		: m_value(value == T(-1) ? xr_wide_id_invalid : static_cast<unsigned int>(value))
	{
	}

	template <typename T, if_narrow<T> = 0>
	xr_wide_id(T) = delete;

	constexpr operator unsigned int() const { return m_value; }

	// bool is one of these too: "flag ? true : id" would become a bool without a word
	template <typename T, if_narrow<T> = 0>
	operator T() const = delete;

	constexpr unsigned int value() const { return m_value; }
	constexpr bool valid() const { return m_value != xr_wide_id_invalid; }

	static constexpr xr_wide_id invalid() { return xr_wide_id(xr_wide_id_invalid); }

	// The id after this one, without the invalid one. After the last one: invalid
	constexpr xr_wide_id next() const
	{
		if (m_value == xr_wide_id_invalid || m_value >= xr_wide_id_max)
			return invalid();
		return xr_wide_id(m_value + 1 == xr_wide_id_invalid ? m_value + 2 : m_value + 1);
	}

	// A number of a script. As before, a negative one counts back from 65536 (-1 is the invalid id).
	static xr_wide_id from_number(double number)
	{
		if (number < 0.)
			return xr_wide_id(static_cast<unsigned int>(static_cast<long long>(number > -65536. ? number : -1.) & 0xFFFF));
		if (!(number <= double(xr_wide_id_max)))
			return invalid();
		return xr_wide_id(static_cast<unsigned int>(number));
	}

	friend constexpr bool operator==(const xr_wide_id& a, const xr_wide_id& b) { return a.m_value == b.m_value; }
	friend constexpr bool operator!=(const xr_wide_id& a, const xr_wide_id& b) { return a.m_value != b.m_value; }
};

// Outside of the class and with the tag deduced, so that they are looked at only when a side IS an id. As friends inside
// of the class MSVC (without /permissive-) finds them for any two numbers and takes "int == enum" for ambiguous
template <typename T>
using xr_wide_id_wide = std::enable_if_t<(std::is_integral_v<T> || std::is_enum_v<T>) && (sizeof(T) >= 4), bool>;
template <typename T>
using xr_wide_id_narrow = std::enable_if_t<std::is_integral_v<T> && (sizeof(T) < 4), bool>;
template <typename T>
using xr_wide_id_int = std::enable_if_t<std::is_same_v<T, int>, bool>;
template <typename A, typename B>
using xr_wide_id_other = std::enable_if_t<!std::is_same_v<A, B>, bool>;

// "id < 0xffff" and "id >= 65535" used to tell a real id from the invalid one. Not any more: use valid()
template <typename Tag, typename T> xr_wide_id_int<T> operator<(const xr_wide_id<Tag>&, T) = delete;
template <typename Tag, typename T> xr_wide_id_int<T> operator<=(const xr_wide_id<Tag>&, T) = delete;
template <typename Tag, typename T> xr_wide_id_int<T> operator>(const xr_wide_id<Tag>&, T) = delete;
template <typename Tag, typename T> xr_wide_id_int<T> operator>=(const xr_wide_id<Tag>&, T) = delete;

// Ids of two kinds
template <typename A, typename B> xr_wide_id_other<A, B> operator==(const xr_wide_id<A>&, const xr_wide_id<B>&) = delete;
template <typename A, typename B> xr_wide_id_other<A, B> operator!=(const xr_wide_id<A>&, const xr_wide_id<B>&) = delete;

template <typename Tag, typename T>
constexpr xr_wide_id_wide<T> operator==(const xr_wide_id<Tag>& a, T b) { return a.value() == static_cast<unsigned int>(b); }
template <typename Tag, typename T>
constexpr xr_wide_id_wide<T> operator!=(const xr_wide_id<Tag>& a, T b) { return a.value() != static_cast<unsigned int>(b); }
template <typename Tag, typename T>
constexpr xr_wide_id_wide<T> operator==(T a, const xr_wide_id<Tag>& b) { return static_cast<unsigned int>(a) == b.value(); }
template <typename Tag, typename T>
constexpr xr_wide_id_wide<T> operator!=(T a, const xr_wide_id<Tag>& b) { return static_cast<unsigned int>(a) != b.value(); }

template <typename Tag, typename T> xr_wide_id_narrow<T> operator==(const xr_wide_id<Tag>&, T) = delete;
template <typename Tag, typename T> xr_wide_id_narrow<T> operator!=(const xr_wide_id<Tag>&, T) = delete;
template <typename Tag, typename T> xr_wide_id_narrow<T> operator==(T, const xr_wide_id<Tag>&) = delete;
template <typename Tag, typename T> xr_wide_id_narrow<T> operator!=(T, const xr_wide_id<Tag>&) = delete;

namespace std
{
	template <typename Tag>
	struct hash<xr_wide_id<Tag>>
	{
		size_t operator()(const xr_wide_id<Tag>& id) const noexcept { return hash<unsigned int>()(id.value()); }
	};
}

using xr_object_id = xr_wide_id<struct xr_object_id_tag>; // ALife::_OBJECT_ID, CObject::ID
using xr_spawn_id = xr_wide_id<struct xr_spawn_id_tag>; // ALife::_SPAWN_ID
using xr_graph_id = xr_wide_id<struct xr_graph_id_tag>; // GameGraph::_GRAPH_ID

static_assert(sizeof(xr_object_id) == 4 && std::is_trivially_copyable_v<xr_object_id>, "ids are kept in packed and copied structures");
