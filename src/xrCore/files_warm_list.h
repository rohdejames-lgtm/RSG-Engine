#pragma once
#include <string>
#include <unordered_set>
#include <vector>

// files_warm_list: the list of files and the rules for the next one, without the engine (tests/files_warm).
namespace files_warm_rules
{
	const size_t max_names = 4000; // in the file, and noted in one session
	const unsigned max_age = 5; // a name goes after this many sessions in which it was not used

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
			if (digits > at && digits + 1 < last && text[digits] == ' ' && age < max_age)
			{
				std::string name = text.substr(digits + 1, last - digits - 1);
				if (wanted(name) && seen.insert(name).second)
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

	// The list for the next session. used: what the game opened in the middle of play, in that order. ready: what was
	// made ready ahead in a way that leaves the game nothing to open later (a sound), so that no use can show.
	// gone: files that are not there any more. A session in which nothing was used changes nothing.
	inline std::vector<entry> next(const std::vector<entry>& before, const std::vector<std::string>& used,
	                               const std::unordered_set<std::string>& ready,
	                               const std::unordered_set<std::string>& gone)
	{
		if (used.empty())
			return before;
		std::vector<entry> list;
		std::unordered_set<std::string> seen;
		for (const std::string& name : used)
			if (wanted(name) && !gone.count(name) && seen.insert(name).second)
				list.push_back(entry{name, 0});
		// then the others, those used last first
		for (unsigned age = 0; age < max_age; ++age)
			for (const entry& e : before)
			{
				const unsigned now = ready.count(e.name) ? e.age : e.age + 1;
				if (now != age || gone.count(e.name) || seen.count(e.name))
					continue;
				seen.insert(e.name);
				list.push_back(entry{e.name, now});
			}
		if (list.size() > max_names)
			list.resize(max_names);
		return list;
	}
}
