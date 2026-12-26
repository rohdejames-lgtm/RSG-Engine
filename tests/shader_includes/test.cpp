#include "stdafx.h"
#include "load_times.h"
#include <random>

files FS;
std::string messages;

static u32 load = 0;
namespace load_times
{
	u32 running() { return load; }
	void sum(const char*, u64) {}
}

namespace before {
#include "before.inc"
}
namespace now {
#include "now.inc"
}

static std::mt19937 dice(11);
static int roll(int n) { return int(dice() % n); }

static std::string source(int files)
{
	static const char* const ends[] = {"\n", "\r\n", "\n\n", "\r"};
	std::string text;
	for (int line = roll(12); line > 0; --line)
	{
		const std::string name = "F" + std::to_string(roll(files + 1)) + (roll(4) ? ".h" : ".H"); // the last is missing
		switch (roll(9))
		{
		case 0: case 1: text += "#include \"" + name + "\""; break;
		case 2: text += " \t#include\t\"" + name + "\" // twice"; break;
		case 3: text += "//#include \"" + name + "\""; break;
		case 4: text += "#include <" + name + ">"; break;
		case 5: text += "#define X \"" + name + "\" #include"; break;
		case 6: text += std::string(4085 + roll(20), ' ') + "#include \"" + name + "\""; break;
		default: text += "float a" + std::to_string(roll(1000)) + ";"; break;
		}
		if (line > 1 || roll(2))
			text += ends[roll(4)];
	}
	return text;
}

int main()
{
	unsigned old_opened = 0, new_opened = 0, sums = 0;
	for (int round = 0; round < 400; ++round)
	{
		FS.all.clear();
		const int files = 1 + roll(6);
		for (int i = 0; i < files; ++i)
			FS.all[(roll(3) ? "r3\\f" : "f") + std::to_string(i) + ".h"] = source(files);
		load = round % 3 ? round + 1 : 0; // every third outside of a load
		for (int shader = 0; shader < 6; ++shader)
		{
			if (!load && roll(2)) // a file is edited between two shaders
				FS.all["f0.h"] = source(files);
			const std::string text = source(files);
			const LPCSTR path = roll(8) ? "r3\\" : nullptr;
			FS.opened = 0;
			messages.clear();
			const u32 a = before::old_sum(text.data(), u32(text.size()), path);
			const std::string old_messages = messages;
			old_opened += FS.opened;
			FS.opened = 0;
			messages.clear();
			const u32 b = now::new_sum(text.data(), u32(text.size()), path);
			new_opened += FS.opened;
			++sums;
			if (a != b || old_messages != messages)
			{
				std::printf("FAIL round %d shader %d: %08x, expected %08x\n", round, shader, b, a);
				return 1;
			}
		}
	}
	if (now::includes.empty())
		return 1;
	std::printf("%u equal sums, files opened: %u before, %u now\n", sums, old_opened, new_opened);
	return 0;
}
