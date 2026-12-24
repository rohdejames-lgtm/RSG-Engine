// CALifeObjectRegistry::save and the wrappers of the server classes (cut out of the engine by run.sh), with real luabind and script
// classes made at random: which function runs in which order, and the bytes of the save. The text is compared with that of the state before.
// save_objects <seed>, or save_objects time [plain]: a registry like that of a save of the game.
#include <luabind/luabind.hpp>
#include <luabind/adopt_policy.hpp>
#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <random>
#include <stack>
#include <string>
#include <vector>
typedef const char* LPCSTR; typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef unsigned char BYTE; typedef int BOOL;
#define IC inline
#define TRUE 1
#define VERIFY(x) do { if (!(x)) { std::printf("VERIFY failed: %s\n", #x); std::exit(1); } } while (0)
#define THROW2(x, y) do {} while (0) // as in a release build
#define START_PROFILE(...) {
#define STOP_PROFILE }
#define xr_delete(p) do { delete p; p = nullptr; } while (0)
template <typename T> T* xr_new() { return new T(); }
static bool s_quiet = false;
static void say(const char* format, ...)
{
	if (s_quiet) return;
	va_list a; va_start(a, format); std::vprintf(format, a); va_end(a); std::putchar('\n');
}
template <typename... A> void Msg(const char* format, A... a) { say(format, a...); }
#include "wide_id.h"
#include "object_id_table.h"

struct { void* mem_alloc(size_t n) { return malloc(n); } void* mem_realloc(void* p, size_t n) { return realloc(p, n); } } Memory;
#define CopyMemory memcpy
struct IWriter
{
	std::stack<u32> chunk_pos;
	virtual ~IWriter() {}
	virtual void w(const void* p, u32 n) = 0;
	virtual void seek(u32 pos) = 0;
	virtual u32 tell() = 0;
	void w_u16(u16 v) { w(&v, 2); }
	void w_u32(u32 v) { w(&v, 4); }
	void open_chunk(u32 type);
	void close_chunk();
};
struct CMemoryWriter : IWriter
{
	u8* data = nullptr; u32 position = 0, mem_size = 0, file_size = 0;
	~CMemoryWriter() { free(data); }
	void w(const void* ptr, u32 count) override;
	void seek(u32 pos) override { position = pos; }
	u32 tell() override { return position; }
	void reserve(u32 count);
};
#include "writer_part.h"

struct NET_Packet
{
	struct { u8 data[16 * 1024]; u32 count; } B; // not cleared, as in the engine
	void w(const void* p, u32 n) { VERIFY(B.count + n <= sizeof(B.data)); if (n) memcpy(B.data + B.count, p, n); B.count += n; }
	void w_begin(u16 type) { B.count = 0; w_u16(type); }
	void w_u8(u8 v) { w(&v, 1); }
	void w_u16(u16 v) { w(&v, 2); }
	void w_u32(u32 v) { w(&v, 4); }
	void w_bool(bool v) { w_u8(v); }
	void w_stringZ(LPCSTR s) { w(s, u32(strlen(s) + 1)); }
};
enum { M_UPDATE = 0, M_SPAWN = 1, OBJECT_CHUNK_DATA = 2 };

struct text // like shared_str
{
	std::shared_ptr<std::string> s;
	void operator=(const std::string& t) { s = std::make_shared<std::string>(t); }
	LPCSTR operator*() const { return s ? s->c_str() : nullptr; }
};
struct ISE_Shape { virtual ~ISE_Shape() {} };
struct shape_def { u8 type; float box[12]; };
struct CSE_Shape : ISE_Shape { std::vector<shape_def> shapes; };
struct CSE_ALifeDynamicObject
{
	char* s_name_replace;
	xr_object_id ID, ID_Parent;
	text s_name;
	std::vector<xr_object_id> children;
	float place[6] = {};
	text m_ini_string;
	std::vector<u8> client_data;
	bool may_save = true, unneeded = false, online = true;
	char size_of_the_real_one[260] = {};

	CSE_ALifeDynamicObject(LPCSTR section) : ID_Parent(0xffff)
	{
		static u32 count = 0;
		s_name = section;
		const std::string n = std::string(section) + "_" + std::to_string(++count);
		s_name_replace = strdup(n.c_str());
	}
	virtual ~CSE_ALifeDynamicObject() { free(s_name_replace); }
	virtual void Spawn_Write(NET_Packet& p, BOOL)
	{
		p.w_begin(M_SPAWN); p.w_stringZ(*s_name); p.w_stringZ(s_name_replace); p.w_u16(0xfe00); p.w(place, 24);
		p.w_u32(ID.value()); p.w_u32(ID_Parent.value()); p.w_u16(u16(client_data.size())); p.w(client_data.data(), u32(client_data.size()));
		STATE_Write(p);
	}
	virtual void UPDATE_Write(NET_Packet& p) { if (online) p.w_u8(1); }
	virtual LPCSTR name_replace() const { return s_name_replace; }
	virtual bool can_save() const { say("object can_save %u", ID.value()); return may_save; }
	virtual ISE_Shape* shape() { return nullptr; }
	virtual bool redundant() const { return unneeded; }
	virtual bool can_switch_online() const { say("object can_switch_online %u", ID.value()); return online; }
	void can_switch_online(bool value) { say("object can_switch_online %u := %d", ID.value(), value); online = value; }
	virtual void STATE_Write(NET_Packet& p) { say("object STATE_Write %u", ID.value()); p.w_stringZ(*m_ini_string ? *m_ini_string : ""); p.w(place, 24); p.w(size_of_the_real_one, 60); }
	virtual void on_register() { say("object on_register %u", ID.value()); }
	virtual void update() { say("object update %u", ID.value()); }
	u32 id() const { return ID.value(); }
};
struct zone : CSE_ALifeDynamicObject, CSE_Shape
{
	zone(LPCSTR s) : CSE_ALifeDynamicObject(s) { shapes.resize(ID_Parent.value() % 3 + 1); }
	ISE_Shape* shape() override { return this; }
	bool can_save() const override { say("zone can_save %u", ID.value()); return may_save && CSE_ALifeDynamicObject::can_save(); }
	void STATE_Write(NET_Packet& p) override { say("zone STATE_Write %u", ID.value()); CSE_ALifeDynamicObject::STATE_Write(p);
		for (const shape_def& d : shapes) { p.w_u8(d.type); p.w(d.box, 48); } }
	void on_register() override { say("zone on_register %u", ID.value()); update(); }
};
struct item : CSE_ALifeDynamicObject
{
	item(LPCSTR s) : CSE_ALifeDynamicObject(s) {}
	void STATE_Write(NET_Packet& p) override { CSE_ALifeDynamicObject::STATE_Write(p); p.w_u16(78); }
	void update() override { say("item update %u, online %d", ID.value(), int(can_switch_online())); }
};
struct half : zone // its class in Lua has a wrapper but registers no function of its own
{
	half(LPCSTR s) : zone(s) {}
	bool can_save() const override { say("half can_save %u", ID.value()); return true; }
	void STATE_Write(NET_Packet& p) override { say("half STATE_Write %u", ID.value()); p.w_u16(79); }
};

struct CALifeObjectRegistry
{
	typedef std::map<xr_object_id, CSE_ALifeDynamicObject*> OBJECT_REGISTRY;
	OBJECT_REGISTRY m_objects;
	object_id_table<CSE_ALifeDynamicObject> m_by_id;
	void add(CSE_ALifeDynamicObject* object);
	void remove(const xr_object_id& id, bool no_assert = false);
	CSE_ALifeDynamicObject* object(const xr_object_id& id, bool no_assert = false) const;
	void save(IWriter& memory_stream, CSE_ALifeDynamicObject* object, u32& object_count);
	void save(IWriter& memory_stream);
	const OBJECT_REGISTRY& objects() const { return m_objects; }
	OBJECT_REGISTRY& objects() { return m_objects; }
};
namespace ALife { typedef xr_object_id _OBJECT_ID; typedef std::vector<xr_object_id> OBJECT_VECTOR; }
#include <xmmintrin.h>
#include "registry_part.h"
#include "save_part.h"

using namespace luabind;
#include "script_export_macroses.h"
template <typename T>
struct wrapper : T, wrap_base
{
	typedef T inherited;
	typedef wrapper<T> self_type;
	wrapper(LPCSTR s) : T(s) {}
	DEFINE_LUA_WRAPPER_METHOD_R2P1_V1(STATE_Write, NET_Packet)
	DEFINE_LUA_WRAPPER_CONST_METHOD_0(can_save, bool)
	DEFINE_LUA_WRAPPER_CONST_METHOD_0(can_switch_online, bool)
	DEFINE_LUA_WRAPPER_METHOD_V0(on_register)
	DEFINE_LUA_WRAPPER_METHOD_V0(update)
};
#define VIRTUALS(a, b) DEFINE_LUABIND_VIRTUAL_FUNCTION(a, b, STATE_Write) DEFINE_LUABIND_VIRTUAL_FUNCTION(a, b, can_save) \
	DEFINE_LUABIND_VIRTUAL_FUNCTION_EXPLICIT_CONST_0(a, b, can_switch_online, bool) DEFINE_LUABIND_VIRTUAL_FUNCTION(a, b, on_register) \
	DEFINE_LUABIND_VIRTUAL_FUNCTION(a, b, update)

static lua_State* L;
static CSE_ALifeDynamicObject* s_made; // taken over from Lua
static long s_calls = 0;
static void take(CSE_ALifeDynamicObject* o) { s_made = o; }
static void lua_say(LPCSTR s) { say("%s", s); }
static int on_error(lua_State* L) { const char* t = lua_tostring(L, -1); const char* at = t ? strstr(t, "]:") : nullptr; say("error %s", at ? at : t ? t : "?"); return 1; }
static void* memory(void*, const void* p, size_t n) { if (n) return realloc((void*)p, n); free((void*)p); return nullptr; }
static void run(const std::string& code)
{
	if (luaL_loadstring(L, code.c_str()) || lua_pcall(L, 0, 0, 0)) { say("script: %s", lua_tostring(L, -1)); lua_pop(L, 1); }
}
static void open_scripts()
{
	luabind::allocator = &memory;
	L = luaL_newstate(); luaL_openlibs(L); open(L); set_pcall_callback(&on_error);
	module(L)[
		class_<NET_Packet>("net_packet").def("w_stringZ", &NET_Packet::w_stringZ).def("w_u8", &NET_Packet::w_u8).def("w_u16", &NET_Packet::w_u16)
			.def("w_bool", &NET_Packet::w_bool),
		class_<CSE_ALifeDynamicObject, wrapper<CSE_ALifeDynamicObject>>("cse_object").def(constructor<LPCSTR>())
			VIRTUALS(CSE_ALifeDynamicObject, wrapper<CSE_ALifeDynamicObject>)
			.def("can_switch_online", (void (CSE_ALifeDynamicObject::*)(bool))&CSE_ALifeDynamicObject::can_switch_online)
			.def("id", &CSE_ALifeDynamicObject::id),
		class_<zone, wrapper<zone>, bases<CSE_ALifeDynamicObject>>("cse_zone").def(constructor<LPCSTR>()) VIRTUALS(zone, wrapper<zone>),
		class_<item, wrapper<item>, bases<CSE_ALifeDynamicObject>>("cse_item").def(constructor<LPCSTR>()) VIRTUALS(item, wrapper<item>),
		class_<half, wrapper<half>, bases<zone>>("cse_half").def(constructor<LPCSTR>()),
		def("take", &take, adopt<1>()), def("say", &lua_say)
	];
}

static std::mt19937 s_random;
static u32 any(u32 n) { return s_random() % n; }
static const char* const names[] = {"STATE_Write", "can_save", "can_switch_online", "on_register", "update"};
static std::vector<std::string> s_classes, s_roots; // and the class of the engine each comes from
static std::vector<bool> s_twice;                   // derived from a class of a script

static std::string body(const std::string& cls, const std::string& base, const std::string& root, int what)
{
	const std::string n = names[what], arg = what == 0 ? ", p" : "", dot = cls + "." + n + " = ";
	const bool answers = what == 1 || what == 2;
	const std::string note = "say('" + cls + " " + n + " ' .. self:id()) ";
	switch (any(what == 0 || answers ? 6 : 8))
	{
	case 0: return dot + "function(self" + arg + ") " + note + (answers ? "return self:id() % 3 > 0" : what == 0 ? "p:w_u8(" + std::to_string(any(256)) + ")" : "") + " end";
	case 1: return dot + "function(self" + arg + ") " + (answers ? "return " : "") + root + "." + n + "(self" + arg + ") end";
	case 2: return dot + "function(self" + arg + ") " + note + (answers ? "return " : "") + base + "." + n + "(self" + arg + ")" + (what == 0 ? " p:w_stringZ('more')" : "") + " end";
	case 3: return dot + root + "." + n; // the engine's own function
	case 4: return dot + base + "." + n;
	case 5: return "local old = " + cls + "." + n + " " + dot + "function(self" + arg + ") " + note + "return old(self" + arg + ") end";
	case 6: return dot + "function(self) " + note + "error('stops') end";
	default: return dot + "nil";
	}
}

// luabind keeps the Lua part of an object only when its class comes straight from one of the engine (object_rep::remove_ownership
// asks only the class above). The game makes no others; here a table keeps them
static CSE_ALifeDynamicObject* make(const std::string& cls, LPCSTR section, bool keep = false)
{
	s_made = nullptr;
	run("local o = " + cls + "('" + section + "') take(o)" + (keep ? " KEPT = KEPT or {} KEPT[#KEPT + 1] = o" : ""));
	return s_made;
}

static void save(CALifeObjectRegistry& registry, u32 room)
{
	CMemoryWriter stream;
#ifndef OLD
	if (room) stream.reserve(room);
#endif
	registry.save(stream);
	u32 sum = 0;
	for (u32 i = 0; i < stream.file_size; ++i) sum = sum * 31 + stream.data[i];
	say("saved %u bytes, sum %08x, at %u", stream.file_size, sum, stream.position);
}

static void random_game(u32 seed)
{
	s_random.seed(seed);
	open_scripts();
	luaJIT_setmode(L, 0, LUAJIT_MODE_ENGINE | (seed % 2 ? LUAJIT_MODE_OFF : LUAJIT_MODE_ON));
	lua_sethook(L, [](lua_State*, lua_Debug*) { ++s_calls; }, LUA_MASKCALL, 0);
	s_classes = s_roots = {"cse_object", "cse_zone", "cse_item", "cse_half"};
	s_twice.assign(4, false);
	CALifeObjectRegistry registry;
	std::vector<CSE_ALifeDynamicObject*> all;
	for (int step = 0; step < 6000; ++step)
	{
		const u32 what = any(100);
		if (what < 2 && s_classes.size() < 60)
		{
			const u32 b = any(u32(s_classes.size()));
			const std::string cls = "se_" + std::to_string(s_classes.size()), base = s_classes[b], root = s_roots[b];
			run("class '" + cls + "' (" + base + ")\nfunction " + cls + ":__init(s) super(s) end");
			s_classes.push_back(cls); s_roots.push_back(root); s_twice.push_back(b > 3);
			for (int i = 0; i < 5; ++i) if (any(2)) run(body(cls, base, root, i));
			say("made %s from %s", cls.c_str(), base.c_str());
		}
		else if (what < 4 && s_classes.size() > 4) // a mod changes a class that is in use
		{
			const u32 c = 4 + any(u32(s_classes.size()) - 4), b = any(5);
			say("changes %s", s_classes[c].c_str());
			run(body(s_classes[c], s_roots[c], s_roots[c], b));
		}
		else if (what < 30)
		{
			const u32 c = any(u32(s_classes.size()));
			static const char* const sections[] = {"zone_mine", "wpn_ak74", "stalker", "physic_object"};
			CSE_ALifeDynamicObject* o = any(4) ? make(s_classes[c], sections[any(4)], c < 4 || s_twice[c])
				: any(2) ? new zone(sections[any(4)]) : static_cast<CSE_ALifeDynamicObject*>(new item(sections[any(4)]));
			VERIFY(o);
			u32 id;
			do id = any(12) ? any(9000) : any(xr_wide_id_max + 1); while (id == 0xffff || registry.object(xr_object_id(id), true));
			o->ID = xr_object_id(id); o->may_save = any(10) > 0; o->unneeded = !any(20); o->online = any(2);
			if (any(3)) o->m_ini_string = std::string(any(300), 'x');
			o->client_data.assign(any(3) ? 0 : any(100), u8(id));
			registry.add(o); all.push_back(o);
			if (!any(4))
			{
				CSE_ALifeDynamicObject* parent = all[any(u32(all.size()))];
				if (parent != o && parent->ID_Parent == 0xffffu) { o->ID_Parent = parent->ID; parent->children.push_back(o->ID); }
			}
		}
		else if (what < 45 && !all.empty()) // the scripts' part of some objects is changed: only the class counts for the engine
		{
			CSE_ALifeDynamicObject* o = all[any(u32(all.size()))];
			o->on_register();
			if (any(2)) o->update();
		}
		else if (what < 90 && !all.empty())
		{
			CSE_ALifeDynamicObject* o = all[any(u32(all.size()))];
			switch (any(4))
			{
			case 0: say("= %d", int(o->can_save())); break;
			case 1: say("= %d", int(o->can_switch_online())); break;
			case 2: o->can_switch_online(any(2)); break;
			case 3:
				NET_Packet p; p.w_begin(5); o->STATE_Write(p);
				u32 sum = 0; for (u32 i = 0; i < p.B.count; ++i) sum = sum * 31 + p.B.data[i];
				say("= %u bytes, %08x", p.B.count, sum);
			}
		}
		else if (what < 95 && !all.empty())
		{
			const u32 k = any(u32(all.size()));
			CSE_ALifeDynamicObject* o = all[k];
			registry.remove(o->ID); delete o; all[k] = all.back(); all.pop_back(); // its id stays with a parent
		}
		else if (what < 98) lua_gc(L, LUA_GCCOLLECT, 0);
		else save(registry, any(2) ? 0 : any(400000));
	}
	save(registry, 0);
	lua_sethook(L, nullptr, 0, 0);
	for (CSE_ALifeDynamicObject* o : all) delete o;
	lua_close(L);
	std::fprintf(stderr, "%ld", s_calls);
}

// As many objects of each kind as in a save of the game; only what the scripts themselves add to se_smart_cover is as there
static void time_it(bool plain)
{
	open_scripts(); s_quiet = true;
	run("class 'forwards' (cse_zone) function forwards:__init(s) super(s) end function forwards:STATE_Write(p) cse_zone.STATE_Write(self, p) end "
	    "class 'untouched' (cse_zone) function untouched:__init(s) super(s) end "
	    "class 'cover' (cse_zone) function cover:__init(s) super(s) self.loopholes = {} for i = 1, 4 do self.loopholes['loophole_' .. i] = true end end "
	    "function cover:STATE_Write(packet) cse_zone.STATE_Write(self, packet) packet:w_stringZ(tostring(self.last_description)) "
	    "local n = 0 for k, v in pairs(self.loopholes) do n = n + 1 end packet:w_u8(n) "
	    "for k, v in pairs(self.loopholes) do packet:w_stringZ(k) packet:w_bool(v) end end");
	if (plain) run("forwards.STATE_Write = cse_zone.STATE_Write");
	std::vector<int> kinds;
	const int counts[] = {10700, 2884, 1935, 9791};
	for (int k = 0; k < 4; ++k) kinds.insert(kinds.end(), counts[k], k);
	std::shuffle(kinds.begin(), kinds.end(), s_random);
	CALifeObjectRegistry registry;
	std::vector<void*> between;
	for (u32 id = 0; id < kinds.size(); ++id)
	{
		static const char* const classes[] = {"forwards", "untouched", "cover"};
		CSE_ALifeDynamicObject* o = kinds[id] < 3 ? make(classes[kinds[id]], "zone_mine_acidic_small") : new item("physic_destroyable_object");
		o->ID = xr_object_id(id); o->m_ini_string = std::string(30 + any(40), 'x');
		for (u32 i = any(6); i--;) between.push_back(malloc(50 + any(400)));
		registry.add(o);
	}
	std::vector<char> other(96 << 20, 1);
	double sum = 0, least = 1e9; u32 size = 0;
	for (int i = 0; i < 12; ++i)
	{
		for (size_t k = 0; k < other.size(); k += 64) ++other[k]; // the frames between two saves
		const auto start = std::chrono::steady_clock::now();
		CMemoryWriter stream;
#ifndef OLD
		stream.reserve(size + size / 16);
#endif
		registry.save(stream);
		const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
		size = stream.file_size;
		if (i > 1) sum += ms / 10, least = std::min(least, ms);
	}
	std::printf("%zu objects, %u KB: %.1f ms, at best %.1f\n", kinds.size(), size / 1024, sum, least);
}

int main(int argc, char** argv)
{
	if (argc > 1 && !strcmp(argv[1], "time")) time_it(argc > 2);
	else random_game(argc > 1 ? atoi(argv[1]) : 1);
	return 0;
}
