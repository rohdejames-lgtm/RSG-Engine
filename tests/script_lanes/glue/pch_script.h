#pragma once
// Stand-ins for the engine, just enough for script_workers_lanes.cpp to compile and run in
// tests/script_lanes. Every engine header that file includes is an empty file beside this one.
#include "lua.hpp"
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t s8;
typedef int BOOL;
typedef std::string xr_string;
#define smart_cast dynamic_cast
inline size_t xr_strlen(const char* text) { return std::strlen(text); }
inline float _abs(float value) { return std::fabs(value); }

extern std::vector<std::string> engine_log;
inline void Msg(const char* format, ...)
{
	char line[2048];
	va_list arguments;
	va_start(arguments, format);
	std::vsnprintf(line, sizeof(line), format, arguments);
	va_end(arguments);
	engine_log.push_back(line);
}

struct Fvector
{
	float x, y, z;
	float distance_to(const Fvector& other) const
	{
		return std::sqrt((x - other.x) * (x - other.x) + (y - other.y) * (y - other.y) + (z - other.z) * (z - other.z));
	}
};

struct IRender_ObjectSpecific
{
	float luminocity;
	virtual ~IRender_ObjectSpecific() {}
	virtual float get_luminocity() { return luminocity; }
};

class CObject
{
public:
	u16 id;
	Fvector position;
	virtual ~CObject() {}
	u16 ID() const { return id; }
	const Fvector& Position() const { return position; }
};

class CGameObject : public CObject
{
public:
	IRender_ObjectSpecific light;
	bool has_light;
	IRender_ObjectSpecific* renderable_ROS() { return has_light ? &light : nullptr; }
};

class CEntity : public CGameObject
{
public:
	bool alive;
	BOOL g_Alive() const { return alive; }
};

class CVisualMemoryManager
{
public:
	const class CCustomMonster* owner;
	bool visible_now(const CGameObject* object) const;
	float visibility_threshold() const { return 35.f; }
};

class CMemoryManager
{
public:
	mutable CVisualMemoryManager m_visual;
	CVisualMemoryManager& visual() const { return m_visual; }
	u32 memory_time(const CObject* object) const;
};

class CCustomMonster : public CEntity
{
public:
	mutable CMemoryManager m_memory;
	CMemoryManager& memory() const { return m_memory; }
};

class CInventoryItem
{
public:
	virtual ~CInventoryItem() {}
};

class CAttachableItem
{
public:
	bool m_enabled;
	virtual ~CAttachableItem() {}
	bool enabled() const { return m_enabled; }
};

class CTorch : public CGameObject, public CInventoryItem, public CAttachableItem
{
};

class CInventory
{
public:
	CTorch* torch;
	CInventoryItem* GetItemFromInventory(const char* name) { return std::strcmp(name, "device_torch") ? nullptr : torch; }
};

class CInventoryOwner
{
public:
	CInventory m_inventory;
	virtual ~CInventoryOwner() {}
	CInventory& inventory() { return m_inventory; }
};

struct CRenderDevice
{
	u32 dwTimeGlobal;
};
extern CRenderDevice Device;

namespace CPU
{
	struct processor
	{
		unsigned int n_threads;
	};
	extern processor ID;
}

struct script_engine_stub
{
	lua_State* state;
	lua_State* lua() { return state; }
};
struct ai_stub
{
	script_engine_stub engine;
	script_engine_stub& script_engine() { return engine; }
};
ai_stub& ai();

// Files: name -> text
struct FS_File
{
	xr_string name;
	bool operator<(const FS_File& other) const { return name < other.name; }
};
typedef std::vector<FS_File> FS_FileSet;
enum { FS_ListFiles = 1 };
struct IReader
{
	const std::string* text;
	void* pointer() const { return const_cast<char*>(text->data()); }
	size_t length() const { return text->size(); }
};
struct files_stub
{
	std::map<std::string, std::string> files;
	void file_list(FS_FileSet& out, const char*, int, const char* mask)
	{
		const std::string folder(mask, std::strchr(mask, '*') - mask);
		for (const auto& file : files)
			if (!file.first.compare(0, folder.size(), folder))
				out.push_back(FS_File{file.first});
	}
	IReader* r_open(const char*, const char* name)
	{
		const auto found = files.find(name);
		return found == files.end() ? nullptr : new IReader{&found->second};
	}
	void r_close(IReader*& reader)
	{
		delete reader;
		reader = nullptr;
	}
};
extern files_stub FS;

namespace ai_compare
{
	enum { kind_visible = 2 };
	extern int enabled;
	extern int added;
	inline bool same(int, float old_value, float new_value)
	{
		const float larger = std::fabs(old_value) > std::fabs(new_value) ? std::fabs(old_value) : std::fabs(new_value);
		return std::fabs(old_value - new_value) <= 1e-4f * (larger > 1.f ? larger : 1.f);
	}
	inline void add(int, const char*, const CObject*, const CObject*, float, float, bool, bool, u32, float, int, u32)
	{
		++added;
	}
}
