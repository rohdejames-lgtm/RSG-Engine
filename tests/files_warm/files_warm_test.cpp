// See run.sh
#include <cstdio>
#include <cstdlib>
#include "files_warm_list.h"

using namespace files_warm_rules;

#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

typedef std::unordered_set<std::string> names;

static bool same(const std::vector<entry>& list, const std::vector<entry>& wanted)
{
	if (list.size() != wanted.size())
		return false;
	for (size_t i = 0; i < list.size(); ++i)
		if (list[i].name != wanted[i].name || list[i].age != wanted[i].age)
			return false;
	return true;
}

int main()
{
	// text and back
	const std::vector<entry> list = {{"c:\\game\\sounds\\a b.ogg", 0}, {"c:\\game\\meshes\\m.ogf", 3}, {"x.dds", 4}};
	CHECK(print(list) == "0 c:\\game\\sounds\\a b.ogg\n3 c:\\game\\meshes\\m.ogf\n4 x.dds\n");
	CHECK(same(parse(print(list)), list));
	// lines of Windows, lines that do not fit, a name twice, an age that is too high, no line end at the end
	CHECK(same(parse("1 a.ogg\r\n\r\nrubbish\n7 old.ogf\n15 old.ogg\n2 \n 3 b.ogg\n99999 c.ogg\n1 a.ogg\n0 d.ogg"),
	           {{"a.ogg", 1}, {"d.ogg", 0}}));
	CHECK(same(parse("14 s.OGG\n4 m.ogf\n5 n.ogf\n"), {{"s.OGG", 14}, {"m.ogf", 4}}));
	CHECK(parse("").empty());
	CHECK(parse("\n\n").empty());
	{
		std::string many;
		for (size_t i = 0; i < max_names + 50; ++i)
			many += "0 f" + std::to_string(i) + ".ogf\n";
		CHECK(parse(many).size() == max_names);
	}

	// only kinds of files that nobody writes while the game runs, whatever the list on the disk says
	CHECK(wanted("a\\b.ogg") && wanted("a/b.OGF") && wanted("b.omf") && wanted("x.y\\b.dds") && wanted("b.skls"));
	CHECK(!wanted("") && !wanted("b") && !wanted("a.ogg\\b") && !wanted("a.ogg/b") && !wanted("b.ltx"));
	CHECK(!wanted("b.scop") && !wanted("b.script") && !wanted("b.xml") && !wanted("b.") && !wanted("b.ogg\n"));
	CHECK(!wanted("shaders_cache\\r4\\accum_mask.vs\\0123") && !wanted("user.ltx") && !wanted("b.ogg.tmp"));
	CHECK(same(parse("0 a.ltx\n1 b.ogg\n0 c.scop\n"), {{"b.ogg", 1}}));
	CHECK(same(next({{"b.ogg", 1}}, {"s.ltx", "m.ogf"}, names()), {{"m.ogf", 0}, {"b.ogg", 2}}));

	// folders the engine writes into: nothing in them or below them, whatever the letters and slashes
	CHECK(below("c:\\game\\appdata\\savedgames\\quick.dds", "c:\\game\\appdata\\savedgames\\"));
	CHECK(below("C:/Game/AppData/savedgames/sub\\quick.dds", "c:\\game\\appdata\\savedgames"));
	CHECK(below("c:\\game\\appdata\\x.dds", "c:\\game\\appdata\\\\"));
	CHECK(!below("c:\\game\\appdata2\\x.dds", "c:\\game\\appdata\\") && !below("c:\\game\\appdata", "c:\\game\\appdata\\"));
	CHECK(!below("c:\\game\\gamedata\\textures\\x.dds", "c:\\game\\appdata\\") && !below("x.dds", "") && !below("", "c:\\"));
	CHECK(!below("x.dds", "\\") && !below("c:\\game\\app", "c:\\game\\appdata\\"));
	CHECK(below_any("d:\\saves\\a.dds", {"c:\\game\\appdata\\", "d:\\saves\\"}) && !below_any("d:\\saves\\a.dds", {}));
	CHECK(sound("a.ogg") && sound("b\\A.OGG") && !sound(".ogg") && !sound("a.ogf") && !sound("ogg") && !sound("a.oggx"));

	// a session in which nothing was used changes nothing
	CHECK(same(next(list, {}, names{"x.dds"}), list));

	// used now: first and age 0, also when it was in the list. The others get older, the oldest go
	CHECK(same(next({{"a.ogf", 0}, {"b.ogf", 1}, {"c.ogf", 4}, {"d.ogf", 3}}, {"n.ogf", "b.ogf", "n.ogf", ""}, names()),
	           {{"n.ogf", 0}, {"b.ogf", 0}, {"a.ogf", 1}, {"d.ogf", 4}}));
	// a sound gets older too, only with a longer life. Gone: out, also when it was used
	CHECK(same(next({{"s.ogg", 4}, {"t.ogg", 2}, {"u.ogg", 1}, {"w.ogg", 14}, {"m.ogf", 4}}, {"v.ogg", "u.ogg"},
	                names{"t.ogg", "u.ogg"}),
	           {{"v.ogg", 0}, {"s.ogg", 5}}));
	// a name with a line end would break the file
	CHECK(same(next({}, {"bad\nname.ogg", "good.ogg"}, names()), {{"good.ogg", 0}}));
	// sounds never push out the other kinds: at most max_sounds of them, the newest
	{
		std::vector<entry> before;
		for (size_t i = 0; i < max_names - 100; ++i)
			before.push_back(entry{"s" + std::to_string(i) + ".ogg", unsigned(i % 14)});
		for (size_t i = 0; i < 100; ++i)
			before.push_back(entry{"m" + std::to_string(i) + ".ogf", 3});
		std::vector<entry> result = next(before, {"new.ogg", "new.dds"}, names());
		size_t sounds = 0, others = 0;
		unsigned oldest_sound = 0;
		for (const entry& e : result)
		{
			sounds += sound(e.name);
			others += !sound(e.name);
			if (sound(e.name) && e.age > oldest_sound)
				oldest_sound = e.age;
		}
		CHECK(sounds == max_sounds && others == 101 && result[0].name == "new.ogg" && result[1].name == "new.dds");
		CHECK(oldest_sound < 14); // the oldest sounds went, not the models
		// and with no use of them they all go in the end
		for (unsigned i = 0; i < max_age_sound; ++i)
			result = next(result, {"new.dds"}, names());
		CHECK(same(result, {{"new.dds", 0}}));
	}
	// those used last stay when there are too many
	{
		std::vector<entry> before;
		for (size_t i = 0; i < max_names; ++i)
			before.push_back(entry{"old" + std::to_string(i) + ".ogf", unsigned(i % 4)});
		const std::vector<entry> result = next(before, {"new1.ogg", "new2.ogg"}, names());
		CHECK(result.size() == max_names);
		CHECK(result[0].name == "new1.ogg" && result[1].name == "new2.ogg" && result[2].age == 1);
		for (size_t i = 1; i < result.size(); ++i)
			CHECK(result[i - 1].age <= result[i].age && result[i].age < max_age);
		CHECK(result.back().age == 4); // those of age 0 to 2 all stayed (3000), of the oldest only what fits
		size_t oldest = 0;
		for (const entry& e : result)
			oldest += e.age == 4;
		CHECK(oldest == max_names - 2 - 3000);
	}
	// five sessions without use and it is gone
	{
		std::vector<entry> l = {{"once.ogf", 0}};
		for (unsigned i = 1; i < max_age; ++i)
		{
			l = next(l, {"other.ogg"}, names());
			CHECK(l.size() == 2 && l[1].name == "once.ogf" && l[1].age == i);
			CHECK(same(parse(print(l)), l));
		}
		l = next(l, {"other.ogg"}, names());
		CHECK(same(l, {{"other.ogg", 0}}));
	}
	// fifteen for a sound: it was made ready ahead, so the game did not open it and no use could show
	{
		std::vector<entry> l = {{"once.ogg", 0}};
		for (unsigned i = 1; i < max_age_sound; ++i)
		{
			l = next(l, {"other.ogf"}, names());
			CHECK(l.size() == 2 && l[1].name == "once.ogg" && l[1].age == i);
			CHECK(same(parse(print(l)), l));
		}
		l = next(l, {"other.ogf"}, names());
		CHECK(same(l, {{"other.ogf", 0}}));
	}
	printf("files_warm: ok\n");
	return 0;
}
