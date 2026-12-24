#pragma once

#include <string>
#include <utility>
#include <vector>
#include "../xrCore/safe_file.h"

// A save is two files that belong together: <name>.scop with the engine's part and <name>.scoc with the scripts' part. The
// scripts write theirs first, straight over the old one. When the engine's part then could not be written, the old .scop was
// left with a new, a cut or an empty .scoc. So the old .scoc is set aside before the scripts write, and it comes back when the
// save fails, or before the next load if the game ended in between.
//
// Which .scoc belongs to which .scop is in the name it is set aside under: <name>.scoc.<number>.old, the number being made
// from the content of the .scop. It comes back only if exactly that .scop is still there. The time of a file says nothing:
// scripts write into the .scoc of older saves too, and the names of autosaves are changed by scripts.
template <typename Files>
class save_pair
{
	Files& m_files;
	std::string m_scop, m_scoc, m_aside; // m_aside is empty if nothing was set aside
	bool m_had_scop = false, m_had_scoc = false;
	unsigned long long m_not_aside = 0; // the content of an old .scoc that lies where the scripts write
	bool m_failed = false, m_wanted = false; // after_scripts
	const char* m_fault = nullptr;     // why there is no scripts' part

	static std::string scoc_of(const std::string& scop) { return scop.substr(0, scop.size() - 5) + ".scoc"; }

	// 0 if it is not a name of a file set aside; scoc: the name it had before
	static unsigned long long number_of(const std::string& name, std::string& scoc)
	{
		const size_t tail = 1 + 16 + 4; // .0123456789abcdef.old
		if (name.size() < tail + 5 || name.compare(name.size() - 4, 4, ".old") || name[name.size() - tail] != '.')
			return 0;
		unsigned long long number = 0;
		for (size_t i = name.size() - tail + 1; i < name.size() - 4; ++i)
		{
			const char c = name[i];
			const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
			if (digit < 0)
				return 0;
			number = number << 4 | unsigned(digit);
		}
		scoc = name.substr(0, name.size() - tail);
		return scoc.compare(scoc.size() - 5, 5, ".scoc") ? 0 : number;
	}

	// All files set aside for saves whose .scoc fits the mask: name, number, name of the .scoc
	struct aside { std::string name, scoc; unsigned long long number; };
	static std::vector<aside> all_aside(Files& files, const std::string& folder, const std::string& scoc_mask)
	{
		std::vector<aside> result;
		files.each(folder.c_str(), (scoc_mask + ".*.old").c_str(), [&](const char* name)
		{
			aside found;
			found.name = folder + name;
			found.number = number_of(found.name, found.scoc);
			if (found.number && (scoc_mask[0] == '*' || found.scoc.size() == folder.size() + scoc_mask.size()))
				result.push_back(found);
		});
		return result;
	}

	void set_aside()
	{
		unsigned long long number = m_files.identity(m_scop.c_str());
		for (int tries = 1; !number && tries < 3; ++tries) // another program holds it, see safe_file::move
		{
			m_files.pause();
			number = m_files.identity(m_scop.c_str());
		}
		if (!number)
			return;

		char tail[32];
		snprintf(tail, sizeof(tail), ".%016llx.old", number);
		const std::string name = m_scoc + tail;
		if (name.size() >= 260) // MAX_PATH
			return;
		// It is there already if an earlier save of this name failed and it could not be put back. Then the .scoc there now
		// is the one of the failed save
		if (m_files.size(name.c_str()) >= 0 || m_had_scoc && safe_file::move(m_files, m_scoc.c_str(), name.c_str()))
			m_aside = name;
	}

	void after(bool written, bool beside)
	{
		if (written)
		{
			const size_t folder = m_scoc.find_last_of("\\/") + 1;
			for (const aside& old : all_aside(m_files, m_scoc.substr(0, folder), m_scoc.substr(folder)))
				m_files.remove(old.name.c_str());
			return;
		}

		if (beside && (!m_aside.empty() || !m_had_scoc)) // the new .scop lies there as .scop.tmp
			safe_file::move(m_files, m_scoc.c_str(), (m_scoc + ".tmp").c_str());
		if (!m_aside.empty())
		{
			if (!safe_file::move(m_files, m_aside.c_str(), m_scoc.c_str()))
				Msg("! The scripts' part of the older save lies there as '%s', the next load tries again to put it back", m_aside.c_str());
		}
		else if (!m_had_scoc)
			m_files.remove(m_scoc.c_str()); // there was none: it is of this save
	}

public:
	explicit save_pair(Files& files) : m_files(files) {}

	// Before the scripts write their part. Does nothing if there is no older save of this name or it cannot be read
	void before_scripts(const char* scop)
	{
		m_scop = scop;
		m_scoc = scoc_of(m_scop);
		m_aside.clear();
		m_not_aside = 0;
		m_fault = nullptr;
		m_failed = m_wanted = false;
		m_had_scop = m_files.size(m_scop.c_str()) >= 0;
		m_had_scoc = m_files.size(m_scoc.c_str()) >= 0;
		// Left from an earlier save. Now, not later: on a full disk it would make room for the .scop after the .scoc was cut
		m_files.remove((m_scop + ".tmp").c_str());
		m_files.remove((m_scoc + ".tmp").c_str());
		if (m_had_scop)
			set_aside();
		if (m_aside.empty() && m_had_scoc)
			m_not_aside = m_files.identity(m_scoc.c_str());
	}

	// After the scripts. failed: their call ended with an error. wanted: they have written parts of other saves
	void after_scripts(bool failed, bool wanted)
	{
		m_failed = failed;
		m_wanted = wanted;
	}

	// Writes the engine's part with write_scop() and settles which .scoc stays
	template <typename Write>
	safe_file::result write(Write&& write_scop)
	{
		// Without its scripts' part a save is none: rather the older one, whole
		const long long size = m_files.size(m_scoc.c_str());
		if (size < 0)
		{
			if (m_failed || m_wanted || m_had_scoc)
				m_fault = m_failed ? "a script failed before the scripts' part of it was written, see the error above" :
					"the scripts wrote no part of it";
		}
		else if (size == 0)
			m_fault = "the scripts' part of it is empty, probably the disk is full";
		else if ((!m_files.flush_written(m_scoc.c_str()) || m_failed) && m_not_aside && m_files.identity(m_scoc.c_str()) == m_not_aside)
			m_fault = m_failed ? "a script failed before the scripts' part of it was written, see the error above" :
				"the scripts could not write their part, another program holds the file";
		const safe_file::result result = m_fault ? safe_file::kept_old : write_scop();
		after(safe_file::is_written(result), result == safe_file::complete_beside || result == safe_file::complete_beside_damaged);
		return result;
	}

	static bool has_scripts_part(Files& files, const char* scop) { return files.size(scoc_of(scop).c_str()) > 0; }
	bool had_scop() const { return m_had_scop; }
	const char* scripts_fault() const { return m_fault; }

	// Before a load: puts back what was set aside when the game ended during a save. Anything that does not belong to the .scop
	// that is there now is left alone; the next good save of that name removes it. Returns how many came back
	static unsigned recover(Files& files, const char* folder)
	{
		unsigned count = 0;
		for (const aside& old : all_aside(files, folder, "*.scoc"))
		{
			const std::string scop = old.scoc.substr(0, old.scoc.size() - 5) + ".scop";
			if (files.identity(scop.c_str()) != old.number)
				continue;
			if (!safe_file::move(files, old.name.c_str(), old.scoc.c_str()))
				continue;
			Msg("! The game ended while it was saving over '%s': the scripts' part of the older save is back", scop.c_str());
			++count;
		}
		return count;
	}
};
