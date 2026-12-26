// Settings files with includes, parents and DLTX mods, read by CInifile as it is in the engine: every value, the file every
// line came from, what DLTX_print says, what is saved, and all of that again after writing. The answers go to a file; run.sh
// builds this with the CInifile of today and with the one whose lines carried their file name, and compares the files.
#include "stdafx.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>

extern BOOL dltx_use_cache;
std::string log_text;
CLocator FS;

void Msg(LPCSTR format, ...)
{
	char line[16384];
	va_list a;
	va_start(a, format);
	vsnprintf(line, sizeof(line), format, a);
	va_end(a);
	log_text += line;
	log_text += '\n';
}

static std::string lower(std::string s) { for (char& c : s) c = c == '/' ? '\\' : char(tolower((u8)c)); return s; }

void CLocator::add_folder(const std::string& root)
{
	for (const auto& e : std::filesystem::recursive_directory_iterator(root))
		if (e.is_regular_file() && lower(e.path().extension().string()) == ".ltx")
			files[lower(e.path().string())] = "\1" + e.path().string(); // read when it is opened
}

static size_t missing;
IReader* CLocator::r_open(LPCSTR name)
{
	const auto f = files.find(lower(name));
	if (f == files.end())
	{
		// a real folder can lack files that lie in the archives of the game: they count as empty
		++missing;
		return new IReader{"\r\n"};
	}
	IReader* r = new IReader;
	r->data = f->second;
	if (r->data[0] == '\1')
	{
		std::ifstream in(r->data.substr(1), std::ios::binary);
		std::stringstream all; all << in.rdbuf();
		r->data = all.str();
	}
	return r;
}

// as PatternMatch of LocatorAPI_defs.cpp
static bool match(LPCSTR s, LPCSTR mask)
{
	LPCSTR cp = 0, mp = 0;
	for (; *s && *mask != '*'; mask++, s++) if (*mask != *s && *mask != '?') return false;
	for (;;)
	{
		if (!*s) { while (*mask == '*') mask++; return !*mask; }
		if (*mask == '*') { if (!*++mask) return true; mp = mask; cp = s + 1; continue; }
		if (*mask == *s || *mask == '?') { mask++, s++; continue; }
		mask = mp; s = cp++;
	}
}

int CLocator::file_list(FS_FileSet& dest, LPCSTR path, u32, LPCSTR mask)
{
	const std::string folder = lower(path), wanted = lower(mask);
	for (auto f = files.lower_bound(folder); f != files.end() && f->first.compare(0, folder.size(), folder) == 0; ++f)
		if (match(f->first.c_str() + folder.size(), wanted.c_str()))
			dest.insert({f->first.c_str() + folder.size()});
	return int(dest.size());
}

static FILE* out;
static size_t lines_seen, with_file, from_mods;
static void text(LPCSTR s) { if (s) fwrite(s, 1, strlen(s) + 1, out); else fwrite("\2", 1, 1, out); } // null is not ""

static void dump(CInifile& ini, bool print = true)
{
	const CInifile& read = ini;
	for (const CInifile::Sect& s : read.sections())
	{
		text(*s.Name);
		if (!s.Name.size()) continue;
		LPCSTR name, value;
		for (int i = 0; ini.r_line(*s.Name, i, &name, &value); ++i)
		{
			text(name);
			text(value);
			LPCSTR file = name ? ini.DLTX_getFilenameOfLine(*s.Name, name) : nullptr;
			text(file);
			const bool mod = name && ini.DLTX_isOverride(*s.Name, name);
			fputc(mod ? '1' : '0', out);
			++lines_seen;
			with_file += file != nullptr;
			from_mods += mod;
		}
	}
	IWriter saved;
	read.save_as(saved, false);
	text(saved.data.c_str());
	// DLTX_print cannot print a line without a file in the CInifile from before
	if (print) ini.DLTX_print(nullptr, nullptr);
	text(log_text.c_str());
	log_text.clear();
}

static std::mt19937 rnd(4711);
static std::string number(const char* what, int n) { return what + std::to_string(rnd() % n); }

static std::string lines(bool mod)
{
	std::string s;
	for (int i = rnd() % 12; i > 0; --i)
	{
		const std::string key = number("Key_", 25);
		switch (rnd() % (mod ? 8 : 5))
		{
		case 0: s += key + "\r\n"; break;
		case 1: s += key + " = \r\n"; break;
		case 2: s += "  " + key + " = a" + number("", 9) + ", b, c ; text\r\n"; break;
		case 3: s += key + " = \"some words; " + number("", 9) + "\"\r\n"; break;
		case 4: s += key + " = " + number("", 99) + " // text\r\n"; break;
		case 5: s += "!" + key + "\r\n"; break;
		case 6: s += ">" + key + " = d, e" + number("", 5) + "\r\n"; break;
		case 7: s += "<" + key + " = b, a" + number("", 9) + "\r\n"; break;
		}
	}
	return s + "\r\n";
}

static void make_files(const std::string& root)
{
	FS.files.clear();
	const auto add = [&](const std::string& name, const std::string& data) { FS.files[lower(root + name)] = data; };
	int section = 0;
	const auto sections = [&](int count)
	{
		std::string s;
		for (; count > 0; --count, ++section)
		{
			s += "[Sect_" + std::to_string(section) + "]";
			for (int p = section ? rnd() % 3 : 0; p > 0; --p)
				s += (s.back() == ']' ? ":" : ",") + number("sect_", section);
			s += "\r\n" + lines(false);
		}
		return s;
	};
	add("system.ltx", sections(5) + "#include \"one\\first.ltx\"\r\n" + sections(3) + "#include \"many\\part_*.ltx\"\r\n");
	add("one\\first.ltx", sections(6) + "#include \"deeper\\Second.ltx\"\r\n" + sections(2));
	add("one\\deeper\\second.ltx", sections(5));
	for (int i = 0; i < 4; ++i) add("many\\part_" + std::to_string(i) + ".ltx", sections(6));
	add("system_other.ltx", sections(1));
	add("mod_system_other_x.ltx", "![sect_1]\r\nkey_1 = never\r\n");
	for (int i = 0; i < 5; ++i)
	{
		std::string s = i == 2 ? "#include \"mods\\inner.ltx\"\r\n" : "";
		for (int k = 0; k < 14; ++k)
			switch (rnd() % 8)
			{
			case 0: s += "@[" + number("new_", 6) + "]\r\n" + lines(true); break;
			case 1: s += "![sect_" + std::to_string(1 + rnd() % (section - 1)) + "]:" + (rnd() % 2 ? "!" : "") + "sect_0\r\n" + lines(true); break;
			case 2: if (rnd() % 4 == 0) { s += "!![" + number("sect_", section) + "]\r\n"; break; } // else as below
			default: s += "![" + number("sect_", section + 2) + "]\r\n" + lines(true);
			}
		add("mod_system_" + std::to_string(i) + ".ltx", s);
	}
	add("mods\\inner.ltx", "![sect_1]\r\n" + lines(true) + "[from_mod]:sect_2\r\n" + lines(false));
}

static void write_and_dump(CInifile& ini, int count)
{
	ini.set_override_names(TRUE);
	for (int i = 0; i < count; ++i)
	{
		const std::string s = rnd() % 5 ? number("sect_", 45) : number("Written_", 8), l = number(rnd() % 3 ? "Key_" : "other_", 25);
		switch (rnd() % 8)
		{
		case 0: ini.remove_line(s.c_str(), l.c_str()); break;
		case 1: if (rnd() % 10 == 0) ini.remove_section(s.c_str()); break;
		case 2: ini.w_string(s.c_str(), l.c_str(), ""); break;
		case 3: ini.w_float(s.c_str(), l.c_str(), float(rnd() % 100)); break;
		default: ini.w_string(s.c_str(), l.c_str(), number("v", 50).c_str());
		}
	}
	dump(ini, false);
}

int main(int argc, char** argv)
{
	out = fopen(argv[1], "wb");
	const auto ms = [](auto from) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count(); };
	if (argc > 2) // a real folder "configs"
	{
		const std::string root = std::string(argv[2]) + "\\";
		FS.add_folder(argv[2]);
		auto from = std::chrono::steady_clock::now();
		CInifile ini((root + "system.ltx").c_str());
		const double load = ms(from);
		log_text.clear();
		size_t count = 0, section_count = 0, bytes = 0;
		for (const auto& s : static_cast<const CInifile&>(ini).sections())
		{
			++section_count;
			count += s.Data.size();
			bytes += s.Data.capacity() * sizeof(CInifile::Item);
#ifndef BEFORE
			bytes += s.Origins.capacity() * sizeof(u16);
			if (s.Origins.size() != s.Data.size()) stop("lines and origins differ in number");
#endif
		}
		bytes += section_count * sizeof(CInifile::Sect);
		from = std::chrono::steady_clock::now();
		size_t sum = 0;
		psIniTextCache = 0;
		for (int r = 0; r < 3; ++r)
			for (const auto& s : static_cast<const CInifile&>(ini).sections())
				for (size_t i = r; i < s.Data.size(); i += 7)
					sum += ini.line_exist(*s.Name, *s.Data[i].first);
		const double asked = ms(from);
		printf("%zu sections, %zu lines (%zu files missing): %.1f MB kept, read in %.0f ms, %zu questions in %.0f ms\n", section_count, count, missing, bytes / 1048576., load, sum, asked);
		dump(ini);
	}
	else
		for (int round = 0; round < 60; ++round)
		{
			CInifile::InvalidateCache();
			make_files("c:\\game\\configs\\");
			CInifile ini("c:\\game\\configs\\system.ltx");
			dump(ini);
			CInifile again("c:\\game\\configs\\system.ltx", FALSE, TRUE, FALSE); // shares the data until it writes
			write_and_dump(again, 300);
			dump(ini); // unchanged by the writing
			// a section put into another file, as mp_config_sections.cpp does
			CInifile other("c:\\game\\none.ltx", FALSE, FALSE, FALSE);
			other.sections().push_back(static_cast<const CInifile&>(ini).sections()[round % 20]);
			dump(other, false);
			write_and_dump(other, 50);
			// no file at all, only written
			CInifile fresh("c:\\game\\fresh.ltx", FALSE, FALSE, FALSE);
			write_and_dump(fresh, 200);
			// from memory, without a name
			IReader stream{FS.files[lower("c:\\game\\configs\\one\\deeper\\second.ltx")]};
			stream.data = "[alone]\r\nkey = 1\r\n";
			CInifile memory(&stream);
			dump(memory);
		}
	fclose(out);
	printf("%zu lines asked, %zu with a file, %zu from mods\n", lines_seen, with_file, from_mods);
}
