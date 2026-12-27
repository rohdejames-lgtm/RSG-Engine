// See run.sh
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>
#include "kept_lists.h"

#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

// as the key of the trade lists: the data of a file, a section, the state of the settings
struct key
{
	std::shared_ptr<const std::vector<int>> data;
	std::string section;
	unsigned long long settings;
	bool operator==(const key& other) const
	{
		return data == other.data && section == other.section && settings == other.settings;
	}
};

typedef std::vector<std::string> list;

int main()
{
	const size_t max = 4;
	kept_lists<key, list> kept(max);
	auto file_a = std::make_shared<const std::vector<int>>(3, 1);
	auto file_b = std::make_shared<const std::vector<int>>(3, 1); // the same content in another place

	CHECK(!kept.find(key{file_a, "buy", 7}));
	kept.keep(key{file_a, "buy", 7}, list{"bread", "vodka"});
	kept.keep(key{file_a, "sell", 7}, list{"bolt"});
	CHECK(kept.size() == 2);
	const list* found = kept.find(key{file_a, "buy", 7});
	CHECK(found && found->size() == 2 && (*found)[1] == "vodka");
	found = kept.find(key{file_a, "sell", 7});
	CHECK(found && found->size() == 1 && (*found)[0] == "bolt");

	// another file, another section, another state of the settings: not found
	CHECK(!kept.find(key{file_b, "buy", 7}));
	CHECK(!kept.find(key{file_a, "show", 7}));
	CHECK(!kept.find(key{file_a, "buy", 8}));

	// the table holds the data: the file can go and a new one in its place is another key
	const void* place = file_a.get();
	file_a.reset();
	CHECK(kept.size() == 2);
	auto file_c = std::make_shared<const std::vector<int>>(3, 1);
	CHECK(file_c.get() != place);

	// keeping a key again replaces its list
	kept.keep(key{file_b, "buy", 7}, list{"old"});
	kept.keep(key{file_b, "buy", 7}, list{"new"});
	CHECK(kept.size() == 3);
	found = kept.find(key{file_b, "buy", 7});
	CHECK(found && found->size() == 1 && (*found)[0] == "new");

	// full: the one asked for longest ago goes, never more than max
	kept.clear();
	CHECK(kept.size() == 0);
	for (int i = 0; i < 4; ++i)
		kept.keep(key{file_b, std::to_string(i), 1}, list{std::to_string(i)});
	CHECK(kept.find(key{file_b, "0", 1})); // 0 is now the newest, 1 the oldest
	kept.keep(key{file_b, "4", 1}, list{"4"});
	CHECK(kept.size() == max);
	CHECK(!kept.find(key{file_b, "1", 1}));
	CHECK(kept.find(key{file_b, "0", 1}));
	CHECK(kept.find(key{file_b, "2", 1}));
	CHECK(kept.find(key{file_b, "3", 1}));
	found = kept.find(key{file_b, "4", 1});
	CHECK(found && (*found)[0] == "4");
	for (int i = 5; i < 200; ++i)
	{
		kept.keep(key{file_b, std::to_string(i), 1}, list{std::to_string(i)});
		CHECK(kept.size() == max);
		found = kept.find(key{file_b, std::to_string(i), 1});
		CHECK(found && (*found)[0] == std::to_string(i));
	}
	CHECK(!kept.find(key{file_b, "0", 1}));

	// a table of size 0 keeps one
	kept_lists<key, list> one(0);
	one.keep(key{file_b, "a", 1}, list{"a"});
	one.keep(key{file_b, "b", 1}, list{"b"});
	CHECK(one.size() == 1 && one.find(key{file_b, "b", 1}) && !one.find(key{file_b, "a", 1}));

	printf("trade_lists: ok\n");
	return 0;
}
