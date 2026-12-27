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
	const std::vector<entry> list = {{"c:\\game\\sounds\\a b.ogg", 0}, {"c:\\game\\meshes\\m.ogf", 3}, {"x", 4}};
	CHECK(print(list) == "0 c:\\game\\sounds\\a b.ogg\n3 c:\\game\\meshes\\m.ogf\n4 x\n");
	CHECK(same(parse(print(list)), list));
	// lines of Windows, lines that do not fit, a name twice, an age that is too high, no line end at the end
	CHECK(same(parse("1 a\r\n\r\nrubbish\n7 old\n2 \n 3 b\n99999 c\n1 a\n0 d"), {{"a", 1}, {"d", 0}}));
	CHECK(parse("").empty());
	CHECK(parse("\n\n").empty());
	{
		std::string many;
		for (size_t i = 0; i < max_names + 50; ++i)
			many += "0 f" + std::to_string(i) + "\n";
		CHECK(parse(many).size() == max_names);
	}

	// a session in which nothing was used changes nothing
	CHECK(same(next(list, {}, names(), names{"x"}), list));

	// used now: first and age 0, also when it was in the list. The others get older, the oldest go
	CHECK(same(next({{"a", 0}, {"b", 1}, {"c", 4}, {"d", 3}}, {"n", "b", "n", ""}, names(), names()),
	           {{"n", 0}, {"b", 0}, {"a", 1}, {"d", 4}}));
	// made ready ahead: keeps its age. Gone: out, also when it was used
	CHECK(same(next({{"s", 4}, {"t", 2}, {"u", 1}}, {"v", "u"}, names{"s"}, names{"t", "u"}), {{"v", 0}, {"s", 4}}));
	// a name with a line end would break the file
	CHECK(same(next({}, {"bad\nname", "good"}, names(), names()), {{"good", 0}}));
	// those used last stay when there are too many
	{
		std::vector<entry> before;
		for (size_t i = 0; i < max_names; ++i)
			before.push_back(entry{"old" + std::to_string(i), unsigned(i % 4)});
		const std::vector<entry> result = next(before, {"new1", "new2"}, names(), names());
		CHECK(result.size() == max_names);
		CHECK(result[0].name == "new1" && result[1].name == "new2" && result[2].age == 1);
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
		std::vector<entry> l = {{"once", 0}};
		for (unsigned i = 1; i < max_age; ++i)
		{
			l = next(l, {"other"}, names(), names());
			CHECK(l.size() == 2 && l[1].name == "once" && l[1].age == i);
			CHECK(same(parse(print(l)), l));
		}
		l = next(l, {"other"}, names(), names());
		CHECK(same(l, {{"other", 0}}));
	}
	printf("files_warm: ok\n");
	return 0;
}
