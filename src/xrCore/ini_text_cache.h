#pragma once
// ini_text_cache: the last answers to "what stands in section S behind L", for one thread. Scripts and the engine ask the
// same few hundred settings of system.ltx again and again, and every question is a binary search through tens of thousands
// of sections, each step of it a cache miss. Here the two names lie next to the answer.
// Engine-free: tests/ini_cache.
#include <cstring>

template <typename Text>
class ini_text_cache
{
	static constexpr size_t pairs = 512; // a question has two places, the newer answer lies in the first

	struct alignas(64) entry
	{
		unsigned long long stamp; // of the sections the answer is from, never 0; 0 = empty
		const Text* text; // null: there is no such line
		unsigned short section, line; // lengths
		char names[108];
	};
	static_assert(sizeof(entry) == 128);

	entry m_entries[pairs * 2] = {};
	entry* m_place = nullptr; // where the last question that was not known belongs, null: the names are too long

public:
	// True if the answer is known. stamp: another number for every state of the sections, never the same one again
	bool find(unsigned long long stamp, const char* S, const char* L, const Text*& text)
	{
		const size_t section = strlen(S), line = strlen(L);
		m_place = nullptr;
		if (section + line > sizeof(entry::names))
			return false;

		unsigned long long hash = stamp * 0x9E3779B97F4A7C15ull + section;
		hash = mix(mix(hash, S, section), L, line);
		entry* const pair = m_entries + (hash >> 32) % pairs * 2;
		for (const entry* e = pair; e < pair + 2; ++e)
			if (e->stamp == stamp && e->section == section && e->line == line && !memcmp(e->names, S, section)
				&& !memcmp(e->names + section, L, line))
			{
				text = e->text;
				return true;
			}
		pair[1] = pair[0];
		m_place = pair;
		m_place->stamp = 0;
		m_place->section = (unsigned short)section;
		m_place->line = (unsigned short)line;
		memcpy(m_place->names, S, section);
		memcpy(m_place->names + section, L, line);
		return false;
	}

	// The answer to the question find() did not know
	void keep(unsigned long long stamp, const Text* text)
	{
		if (!m_place)
			return;
		m_place->text = text;
		m_place->stamp = stamp;
		m_place = nullptr;
	}

private:
	static unsigned long long mix(unsigned long long hash, const char* s, size_t size)
	{
		for (; size >= 8; size -= 8, s += 8)
		{
			unsigned long long part;
			memcpy(&part, s, 8);
			hash = (hash ^ part) * 0xFF51AFD7ED558CCDull;
			hash ^= hash >> 32;
		}
		unsigned long long part = 0;
		memcpy(&part, s, size);
		hash = (hash ^ part) * 0xFF51AFD7ED558CCDull;
		return hash ^ (hash >> 32);
	}
};
