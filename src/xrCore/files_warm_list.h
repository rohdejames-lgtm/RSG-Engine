#pragma once
#include <string>
#include <unordered_set>
#include <vector>

// files_warm_list: the list of files and the rules for the next one, without the engine (tests/files_warm).
namespace files_warm_rules
{
	const size_t max_names = 4000; // in the file, and noted in one session
	const size_t max_sounds = 2000; // of them sounds at most: they stay longer and must not push out the other kinds
	const unsigned max_age = 5; // a name goes after this many sessions in which it was not used
	// A sound that was made ready ahead is not opened again by the game, so its use cannot show. It gets older like
	// the others, only with a longer life; after that the game opens it once in mid-play and it is noted again.
	const unsigned max_age_sound = 15;

	struct entry
	{
		std::string name;
		unsigned age; // sessions since its last use
	};

	// Only kinds of files that the game reads and nobody writes while it runs: sounds, models, motions, textures and
	// the like. A settings file, a save or a compiled shader may be written at any moment by a script, the player or
	// the engine, and must not be found open by another thread then.
	inline bool wanted(const std::string& name)
	{
		static const char* const kinds[] = {".ogg", ".ogf", ".omf", ".dds", ".anm", ".ppe", ".thm", ".seq", ".ogm",
		                                    ".skl", ".skls", ".bones"};
		if (name.empty() || name.find_first_of("\r\n") != std::string::npos)
			return false;
		const size_t dot = name.find_last_of(".\\/");
		if (dot == std::string::npos || name[dot] != '.')
			return false;
		std::string kind = name.substr(dot);
		for (char& c : kind)
			if (c >= 'A' && c <= 'Z')
				c = char(c - 'A' + 'a');
		for (const char* k : kinds)
			if (kind == k)
				return true;
		return false;
	}

	inline bool sound(const std::string& name)
	{
		const size_t n = name.size();
		return n > 4 && name[n - 4] == '.' && (name[n - 3] | 32) == 'o' && (name[n - 2] | 32) == 'g' &&
		       (name[n - 1] | 32) == 'g';
	}

	inline unsigned life(const std::string& name) { return sound(name) ? max_age_sound : max_age; }

	// The file lies in the folder or below it. Both are full names; large and small letters and the two slashes
	// count as the same. For the folders that the engine writes into (saves, logs, screenshots, shader cache).
	inline bool below(const std::string& name, const std::string& folder)
	{
		const auto same = [](char a, char b)
		{
			if (a >= 'A' && a <= 'Z')
				a = char(a - 'A' + 'a');
			if (b >= 'A' && b <= 'Z')
				b = char(b - 'A' + 'a');
			return a == b || ((a == '\\' || a == '/') && (b == '\\' || b == '/'));
		};
		size_t length = folder.size();
		while (length && (folder[length - 1] == '\\' || folder[length - 1] == '/'))
			--length;
		if (!length || name.size() <= length)
			return false;
		for (size_t i = 0; i < length; ++i)
			if (!same(name[i], folder[i]))
				return false;
		return name[length] == '\\' || name[length] == '/';
	}

	inline bool below_any(const std::string& name, const std::vector<std::string>& folders)
	{
		for (const std::string& folder : folders)
			if (below(name, folder))
				return true;
		return false;
	}

	// One "age name" per line. A line that does not fit is left out
	inline std::vector<entry> parse(const std::string& text)
	{
		std::vector<entry> list;
		std::unordered_set<std::string> seen;
		size_t at = 0;
		while (at < text.size() && list.size() < max_names)
		{
			size_t end = text.find('\n', at);
			if (end == std::string::npos)
				end = text.size();
			size_t last = end;
			while (last > at && (text[last - 1] == '\r' || text[last - 1] == ' '))
				--last;
			size_t digits = at;
			unsigned age = 0;
			while (digits < last && text[digits] >= '0' && text[digits] <= '9' && digits - at < 4)
				age = age * 10 + unsigned(text[digits++] - '0');
			if (digits > at && digits + 1 < last && text[digits] == ' ' && age < max_age_sound)
			{
				std::string name = text.substr(digits + 1, last - digits - 1);
				if (wanted(name) && age < life(name) && seen.insert(name).second)
					list.push_back(entry{name, age});
			}
			at = end + 1;
		}
		return list;
	}

	inline std::string print(const std::vector<entry>& list)
	{
		std::string text;
		for (const entry& e : list)
		{
			text += std::to_string(e.age);
			text += ' ';
			text += e.name;
			text += '\n';
		}
		return text;
	}

	// The list for the next session. used: what the game opened in the middle of play, in that order.
	// gone: files that are not there any more, or that lie where the engine writes. A session in which nothing was
	// used changes nothing. Every name that was not used gets one session older, a sound too (max_age_sound).
	inline std::vector<entry> next(const std::vector<entry>& before, const std::vector<std::string>& used,
	                               const std::unordered_set<std::string>& gone)
	{
		if (used.empty())
			return before;
		std::vector<entry> list;
		std::unordered_set<std::string> seen;
		size_t sounds = 0;
		const auto add = [&](const std::string& name, unsigned age)
		{
			if (list.size() >= max_names || gone.count(name) || seen.count(name))
				return;
			const bool is_sound = sound(name);
			if (is_sound && sounds >= max_sounds)
				return;
			sounds += is_sound;
			seen.insert(name);
			list.push_back(entry{name, age});
		};
		for (const std::string& name : used)
			if (wanted(name))
				add(name, 0);
		// then the others, those used last first
		for (unsigned age = 1; age < max_age_sound; ++age)
			for (const entry& e : before)
				if (e.age + 1 == age && age < life(e.name))
					add(e.name, age);
		return list;
	}
}
