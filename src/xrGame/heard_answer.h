#pragma once
#include <cstdint>

// g_heard_enemy_answer_ms: may a noise be judged with the script's older answer to "is this my enemy"?
// asked: when the script gave it, times in milliseconds. Up to a quarter earlier than the limit, by the pair: otherwise
// everyone who heard the same first shot asks again in the same frame.
inline bool heard_answer_usable(uint32_t now, uint32_t asked, int limit, uint16_t listener, uint16_t source)
{
	if (limit <= 0)
		return false;
	const uint32_t pair = (uint32_t(listener) * 2654435761u) ^ (uint32_t(source) * 2246822519u);
	const uint32_t early = (pair >> 16) % (uint32_t(limit) / 4 + 1);
	return now - asked < uint32_t(limit) - early;
}
