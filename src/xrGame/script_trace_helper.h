#pragma once
#include <limits>
#include <type_traits>

// The helpers that compiled Lua code may call (script_trace_calls.h). Without Lua and luabind.
//
// A helper gets the pointers out of the userdata and gives a number, yes_no or text, or no_answer. no_answer: the
// function runs as always, with its messages and errors. So a helper needs to know the common case only. The rules:
//   - it only reads, and it reads what the function reads. It may be called once more than the script calls
//   - it never logs, and never runs Lua: no lua_game_object(), no script_log()
//   - null, an object that is gone or one of the wrong class: no_answer
// Nothing may leave it but the return. Compiled code has no unwind information, neither LuaJIT nor Windows can pass it.
// guarded catches what it can, access violations included, and gives no_answer.
namespace script_trace_calls
{
	struct no_answer {};

	struct number
	{
		using result = double;
		static constexpr char kind = 'n';
		double value;
		number(no_answer) : value(std::numeric_limits<double>::quiet_NaN()) {}
		// As luabind gives it to Lua
		template <class T, std::enable_if_t<std::is_arithmetic_v<T>, int> = 0>
		number(T v) : value(static_cast<double>(v)) {}
		template <class T, std::enable_if_t<std::is_enum_v<T>, int> = 0>
		number(T v) : value(static_cast<double>(static_cast<std::underlying_type_t<T>>(v))) {}
	};

	struct yes_no
	{
		using result = double;
		static constexpr char kind = 'b';
		double value;
		yes_no(no_answer) : value(std::numeric_limits<double>::quiet_NaN()) {}
		yes_no(bool v) : value(v ? 1. : 0.) {}
		template <class T> yes_no(T) = delete;
	};

	// It must stay where it is until the caller has copied it
	struct text
	{
		using result = const char*;
		static constexpr char kind = 's';
		const char* value;
		text(no_answer) : value(nullptr) {}
		text(const char* v) : value(v) {}
	};

	inline unsigned faults = 0; // caught by guarded

	template <class T> struct argument;
	template <class T> struct argument<const T*> { static constexpr char kind = 'o'; };
	template <> struct argument<const char*> { static constexpr char kind = 's'; };
	template <> struct argument<int> { static constexpr char kind = 'i'; };

	template <auto F> struct guarded;

	template <class R, class... A, R (*F)(A...)>
	struct guarded<F>
	{
		static_assert(sizeof...(A) <= 2, "luaJIT_HostFunction takes an object and one argument");
		static constexpr char result = R::kind;
		static constexpr char arguments[4] = {argument<A>::kind..., 0};

		static typename R::result call(A... a)
		{
#ifdef _MSC_VER
			__try
			{
				return F(a...).value;
			}
			__except (1) // EXCEPTION_EXECUTE_HANDLER
			{
				++faults;
				return R(no_answer()).value;
			}
#else
			return F(a...).value;
#endif
		}
	};
}
