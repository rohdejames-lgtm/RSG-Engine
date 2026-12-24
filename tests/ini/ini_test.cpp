// Test of CInifile::line_exist: the engine's own section_exist, line_exist and r_section (cut out of
// Xr_ini.cpp by run.sh) against stand-ins for the types they use. The old line_exist is rebuilt here
// from section_exist + r_section, exactly as it read before, and both are asked the same questions.
#include <algorithm>
#include <cassert>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

typedef int BOOL;
typedef const char* LPCSTR;
#define TRUE 1
#define FALSE 0

struct shared_str
{
	std::string text;
	shared_str() {}
	shared_str(const char* s) : text(s) {}
	const char* operator*() const { return text.c_str(); }
};
static int xr_strcmp(const char* a, const char* b) { return strcmp(a, b); }
static int xr_strcmp(const shared_str& a, const char* b) { return strcmp(*a, b); }
static void xr_strcpy(char* dest, size_t size, const char* src)
{
	if (strlen(src) >= size) throw std::runtime_error("too long");
	strcpy(dest, src);
}
static void strlwr(char* s) { for (; *s; ++s) *s = char(tolower((unsigned char)*s)); }
#define R_ASSERT2(e, text) do { if (!(e)) throw std::runtime_error("assert"); } while (0)
#define DEBUG_INFO 0
struct { void fatal(int, const char*, const char*) { throw std::runtime_error("fatal"); } } Debug;

class CInifile
{
public:
	struct Item { shared_str first, second; };
	struct item_comparator
	{
		bool operator()(const Item& x, LPCSTR y) const { return xr_strcmp(*x.first, y) < 0; }
	};
	struct Sect { shared_str Name; std::vector<Item> Data; };
	typedef std::vector<Sect> Root;
	typedef Root::const_iterator RootCIt;

	std::shared_ptr<Root> m_data = std::make_shared<Root>();
	const Root& data() const { return *m_data; }

	BOOL section_exist(LPCSTR S) const;
	BOOL line_exist(LPCSTR S, LPCSTR L) const;
	const shared_str* find_text(LPCSTR S, LPCSTR L) const;
	const Sect& r_section(LPCSTR S) const;
	BOOL r_line(LPCSTR S, int L, const char** N, const char** V) const;
	BOOL old_line_exist(LPCSTR S, LPCSTR L) const;
};

bool sect_pred(const CInifile::Sect& x, LPCSTR val) noexcept { return xr_strcmp(x.Name, val) < 0; }

#include "cut.inl"

// CInifile::line_exist as it was before the change
BOOL CInifile::old_line_exist(LPCSTR S, LPCSTR L) const
{
	if (!section_exist(S)) return FALSE;

	const Sect& I = r_section(S);
	auto A = std::lower_bound(I.Data.begin(), I.Data.end(), L, item_comparator());
	return A != I.Data.end() && xr_strcmp(*A->first, L) == 0;
}

// 0 / 1, or 2 when the engine would stop with a fatal error
template <typename F> static int answer(F f)
{
	try { return f() ? 1 : 0; }
	catch (const std::runtime_error&) { return 2; }
}

int main()
{
	std::mt19937 random(12345);
	const char* lines[] = {"class", "cost", "inv_weight", "visual", "zz"};
	// names as loaded (lower case), plus what must never be loaded but would show a difference:
	// a name with capitals, with and without a lower-case twin, and an empty name
	std::vector<std::string> names = {"", "Mixed", "ONLYUPPER", "mixed", "wpn_ak74", "wpn_ak74u", "ammo_5.45x39_fmj",
		"stalker", "m_stalker_e", "actor", std::string(255, 'a'), std::string(255, 'B')};
	for (int i = 0; i < 300; ++i)
		names.push_back("sect_" + std::to_string(random() % 5000));

	CInifile ini;
	for (const std::string& n : names)
	{
		CInifile::Sect s;
		s.Name = n.c_str();
		for (const char* l : lines)
			if (random() % 2)
				s.Data.push_back({l, (n + ":" + l).c_str()});
		ini.m_data->push_back(s);
	}
	std::sort(ini.m_data->begin(), ini.m_data->end(),
	          [](const CInifile::Sect& a, const CInifile::Sect& b) { return xr_strcmp(*a.Name, *b.Name) < 0; });
	ini.m_data->erase(std::unique(ini.m_data->begin(), ini.m_data->end(),
	          [](const CInifile::Sect& a, const CInifile::Sect& b) { return !xr_strcmp(*a.Name, *b.Name); }), ini.m_data->end());

	std::vector<std::string> asked = names;
	for (const char* extra : {"missing", "MIXED", "onlyupper", "WPN_AK74", "Wpn_ak74", "sect_", "zzzz", " "})
		asked.push_back(extra);
	asked.push_back(std::string(256, 'a')); // does not fit the engine's buffer
	asked.push_back(std::string(300, 'B'));

	int compared = 0, yes = 0, fatal = 0;
	for (const std::string& s : asked)
		for (const char* l : {"class", "cost", "inv_weight", "visual", "zz", "absent", ""})
		{
			int before = answer([&] { return ini.old_line_exist(s.c_str(), l); });
			int after = answer([&] { return ini.line_exist(s.c_str(), l); });
			if (before != after)
			{
				printf("[%.40s] %s: was %d, is %d\n", s.c_str(), l, before, after);
				return 1;
			}
			// the text r_string gives, found in the same search (section names are looked up in lower case)
			std::string section = s;
			for (char& c : section) c = char(tolower((unsigned char)c));
			if (after == 1 && ini.find_text(s.c_str(), l)->text != section + ":" + l)
			{
				printf("[%.40s] %s: wrong text\n", s.c_str(), l);
				return 1;
			}
			++compared;
			yes += before == 1;
			fatal += before == 2;
		}
	assert(yes > 100 && fatal > 0);

	int read = 0;
	for (const CInifile::Sect& s : ini.data())
	{
		if (std::any_of(s.Name.text.begin(), s.Name.text.end(), [](char c) { return c >= 'A' && c <= 'Z'; }))
			continue; // is looked for in lower case
		if (s.Name.text.empty())
			continue;
		for (int l = -2; l < int(s.Data.size()) + 2; ++l)
		{
			const char *name = "untouched", *value = name, *const before = name;
			const bool there = l >= 0 && l < int(s.Data.size());
			if (!!ini.r_line(*s.Name, l, &name, &value) != there || name != (there ? *s.Data[l].first : before) ||
			    value != (there ? *s.Data[l].second : before))
			{
				printf("[%s] line %d: wrong\n", *s.Name, l);
				return 1;
			}
			read += there;
		}
	}
	printf("%d lines read by number\n", read);
	printf("%d questions, %d found, %d fatal in both, all the same\n", compared, yes, fatal);
	return 0;
}
