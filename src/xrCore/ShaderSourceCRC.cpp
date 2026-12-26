#include "stdafx.h"
#include "ShaderSourceCRC.h"
#include "load_times.h"
#include <map>
#include <mutex>

namespace
{
typedef xr_vector<xr_string> IncludeNames;

struct ShaderInclude
{
	bool found = false;
	xr_vector<char> text;
	IncludeNames includes; // in the order of the text
};

// The includes that are being read, the innermost first
struct OpenInclude
{
	LPCSTR name;
	const OpenInclude* outer;
};

// Nearly all shaders of a level include the same few files. While a level loads they stay here; else only for the
// one shader that is asked for, so that a file changed between two loads is seen
std::mutex includesGuard;
std::map<xr_string, ShaderInclude> includes;
u32 includesLoad = 0;

IReader* openShaderInclude(LPCSTR shaderPath, LPCSTR includeName)
{
	string_path includePath;
	strconcat(sizeof(includePath), includePath, shaderPath ? shaderPath : "", includeName);

	IReader* reader = FS.r_open("$game_shaders$", includePath);
	if (reader)
		return reader;

	return FS.r_open("$game_shaders$", includeName);
}

bool getIncludeName(LPCSTR sourceLine, string_path& includeName)
{
	string4096 line;
	xr_strcpy(line, sourceLine);
	_Trim(line);

	if (!line[0] || line[0] != '#' || !strstr(line, "#include"))
		return false;

	if (!_GetItem(line, 1, includeName, '"'))
		return false;

	xr_strlwr(includeName);
	return true;
}

void findShaderIncludes(const char* sourceData, u32 sourceSize, IncludeNames& names)
{
	const char* cursor = sourceData;
	const char* const sourceEnd = sourceData + sourceSize;

	while (cursor < sourceEnd)
	{
		const char* const lineBegin = cursor;
		while (cursor < sourceEnd && *cursor != '\r' && *cursor != '\n')
			++cursor;

		const size_t lineLength = cursor - lineBegin;

		while (cursor < sourceEnd && (*cursor == '\r' || *cursor == '\n'))
			++cursor;

		if (lineLength >= sizeof(string4096))
			continue;

		string4096 line;
		CopyMemory(line, lineBegin, lineLength);
		line[lineLength] = 0;

		string_path includeName;
		if (getIncludeName(line, includeName))
			names.push_back(includeName);
	}
}

const ShaderInclude& getShaderInclude(LPCSTR shaderPath, LPCSTR includeName)
{
	xr_string key = shaderPath ? shaderPath : "";
	key += '|';
	key += includeName;
	const auto known = includes.find(key);
	if (known != includes.end())
		return known->second;

	ShaderInclude& include = includes[key];
	if (IReader* reader = openShaderInclude(shaderPath, includeName))
	{
		const char* const text = static_cast<const char*>(reader->pointer());
		include.found = true;
		include.text.assign(text, text + u32(reader->length()));
		FS.r_close(reader);
		findShaderIncludes(include.text.data(), u32(include.text.size()), include.includes);
	}
	return include;
}

void addShaderIncludesCrc32(const IncludeNames& names, LPCSTR shaderPath, const OpenInclude* open, u32& crc)
{
	for (const xr_string& name : names)
	{
		// A file that includes itself, directly or through others, is already in the sum
		bool isOpen = false;
		for (const OpenInclude* include = open; include && !isOpen; include = include->outer)
			isOpen = !xr_strcmp(include->name, name.c_str());
		if (isOpen)
			continue;

		const ShaderInclude& include = getShaderInclude(shaderPath, name.c_str());
		if (!include.found)
		{
			Msg("! Shader source CRC: can't find include '%s', skipping it for cache validation", name.c_str());
			continue;
		}

		const OpenInclude self = {name.c_str(), open};
		crc = crc32(include.text.data(), u32(include.text.size()), crc);
		addShaderIncludesCrc32(include.includes, shaderPath, &self, crc);
	}
}
} // namespace

u32 getShaderSourceCrc32(const void* sourceData, u32 sourceSize, LPCSTR shaderPath)
{
	const u64 start = CPU::QPC();
	u32 crc = 0;
	{
		std::lock_guard<std::mutex> guard(includesGuard);
		const u32 load = load_times::running();
		if (!load || load != includesLoad)
			includes.clear();
		includesLoad = load;

		IncludeNames names;
		crc = crc32(sourceData, sourceSize, crc);
		findShaderIncludes(static_cast<const char*>(sourceData), sourceSize, names);
		addShaderIncludesCrc32(names, shaderPath, nullptr, crc);
	}
	load_times::sum("shader source compared with the cache", CPU::QPC() - start);
	return crc;
}
