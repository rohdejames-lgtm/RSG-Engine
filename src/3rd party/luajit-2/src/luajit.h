/*
** LuaJIT -- a Just-In-Time Compiler for Lua. https://luajit.org/
**
** Copyright (C) 2005-2026 Mike Pall. All rights reserved.
**
** Permission is hereby granted, free of charge, to any person obtaining
** a copy of this software and associated documentation files (the
** "Software"), to deal in the Software without restriction, including
** without limitation the rights to use, copy, modify, merge, publish,
** distribute, sublicense, and/or sell copies of the Software, and to
** permit persons to whom the Software is furnished to do so, subject to
** the following conditions:
**
** The above copyright notice and this permission notice shall be
** included in all copies or substantial portions of the Software.
**
** THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
** EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
** MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
** IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
** CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
** TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
** SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
**
** [ MIT license: https://www.opensource.org/licenses/mit-license.php ]
*/

#ifndef _LUAJIT_H
#define _LUAJIT_H

#include "lua.h"

/*
** 2.0.4 with the fixes of https://github.com/LuaJIT/LuaJIT, branch v2.0, up to
** d7b8df8edd962bd5acb800c86be5ad88d407bd37 (2026-11-19). Scripts can read the
** version (jit.version), so it stays.
*/
#define LUAJIT_VERSION		"LuaJIT 2.0.4"
#define LUAJIT_VERSION_NUM	20004  /* Version 2.0.4 = 02.00.04. */
#define LUAJIT_VERSION_SYM	luaJIT_version_2_0_4
#define LUAJIT_COPYRIGHT	"Copyright (C) 2005-2026 Mike Pall"
#define LUAJIT_URL		"https://luajit.org/"

/* Modes for luaJIT_setmode. */
#define LUAJIT_MODE_MASK	0x00ff

enum {
  LUAJIT_MODE_ENGINE,		/* Set mode for whole JIT engine. */
  LUAJIT_MODE_DEBUG,		/* Set debug mode (idx = level). */

  LUAJIT_MODE_FUNC,		/* Change mode for a function. */
  LUAJIT_MODE_ALLFUNC,		/* Recurse into subroutine protos. */
  LUAJIT_MODE_ALLSUBFUNC,	/* Change only the subroutines. */

  LUAJIT_MODE_TRACE,		/* Flush a compiled trace. */

  LUAJIT_MODE_WRAPCFUNC = 0x10,	/* Set wrapper mode for C function calls. */

  LUAJIT_MODE_MAX
};

/* Flags or'ed in to the mode. */
#define LUAJIT_MODE_OFF		0x0000	/* Turn feature off. */
#define LUAJIT_MODE_ON		0x0100	/* Turn feature on. */
#define LUAJIT_MODE_FLUSH	0x0200	/* Flush JIT-compiled code. */

/* LuaJIT public C API. */

/* Control the JIT engine. */
LUA_API int luaJIT_setmode(lua_State *L, int idx, int mode);

/* Low-overhead profiling API (backported from LuaJIT 2.1). */
typedef void (*luaJIT_profile_callback)(void *data, lua_State *L,
					int samples, int vmstate);
LUA_API void luaJIT_profile_start(lua_State *L, const char *mode,
				  luaJIT_profile_callback cb, void *data);
LUA_API void luaJIT_profile_stop(lua_State *L);
/* Mode 'x' starts no timer thread: every call of luaJIT_profile_tick is one sample. */
LUA_API void luaJIT_profile_tick(void);
LUA_API int luaJIT_profile_running(void);
/* Mode 'x': samples in compiled code are not in the callback's count. The callback asks for them here,
** one per call, until the result is 0. short_src has LUA_IDSIZE characters. */
LUA_API int luaJIT_profile_trace(lua_State *L, char *short_src, int *linedefined, int *line);
LUA_API const char *luaJIT_profile_dumpstack(lua_State *L, const char *fmt,
					     int depth, size_t *len);

/* Speed up the GC userdata walk of this state (one state per process). */
LUA_API void luaJIT_gc_udhint(lua_State *L);

/* Shortcut for __index metamethods that are C functions of the host and only look into tables.
** An index with a string key on an object whose __index is the registered function asks 'find' where that
** function would look, and lj_meta_tget() looks there itself instead of calling the function.
** The result must be the one the function gives: when in doubt 'find' returns 0 and the function is called.
** 'find' must not use the Lua API or keep anything, it only reads the memory of the userdata. */
typedef struct luaJIT_IndexPlan {
  int ref[3];		/* References in the registry: tables to look into, in this order. */
  int nref;
  int getters;		/* One more table or 0: a C function found there is called like __index itself. */
  int complete;		/* Whatever is in none of the tables is nil. Otherwise the function decides. */
  /* What lua_topointer() gives for the tables of ref and getters, or 0 (as at the start): look the reference up in the
  ** registry. The two for luaJIT_setnewindex() must be set. With
  ** many objects each of these registry entries is a cache miss of its own. */
  const void *near_ref[3];
  const void *near_getters;
} luaJIT_IndexPlan;
typedef int (*luaJIT_IndexFind)(const void *ud, const char *key, size_t len, luaJIT_IndexPlan *plan);
#define LUAJIT_INDEX_SLOTS	4
/* find == NULL: 'index' serves tables, and its first upvalue is a table of names for which it gives nil. */
LUA_API void luaJIT_setindex(lua_State *L, int slot, lua_CFunction index, luaJIT_IndexFind find);

/* The same for one __newindex function. A string key that is not in the table 'near_getters' of the plan is written
** into the table near_ref[0], as if the script had written it there. Otherwise, or if 'find' returns 0 or that table has
** a metatable, the function is called. */
LUA_API void luaJIT_setnewindex(lua_State *L, lua_CFunction newindex, luaJIT_IndexFind find);

/* Whether an index of a table with a name follows __index from table to table without a call for each step: *on, read at
** every index, for all states of the process. The results are the same. Without this call it does. */
LUA_API void luaJIT_setdirect(const int *on);

/* The numbers 1 to n of the table at idx as lua_tointeger() gives them, and 'other' for whatever is no number. */
LUA_API void luaJIT_getints(lua_State *L, int idx, int n, int *out, int other);

/* lua_pushstring() for a name that is asked for again and again. The string is never collected, so what this returns
** stands for it as long as the state lives. */
LUA_API const void *luaJIT_fixedname(lua_State *L, const char *name);
/* table[name] on the stack, without metatables. table: from lua_topointer(), name: from luaJIT_fixedname().
** Returns 0 and pushes nothing if that is nil and the table has a metatable. */
LUA_API int luaJIT_pushfield(lua_State *L, const void *table, const void *name);

/* Name of the metatable field that marks userdata of the host, and the question for it.
** 1: the field is there and true, 0: it is not, -1: ask in the usual way. */
LUA_API void luaJIT_setudatamark(lua_State *L, const char *name);
LUA_API int luaJIT_udatamark(lua_State *L, int idx);

/* What the trace recorder did in this state: name and count of each reason to give up. Returns NULL behind the last.
** i = -5: calls of luaJIT_sethost functions recorded, -4: all traces thrown away, -3: traces started, -2: compiled,
** -1: given up for good (blacklisted). */
LUA_API const char *luaJIT_tracestat(lua_State *L, int i, unsigned int *count);

/* Functions of the host that compiled code calls by itself, instead of leaving to the interpreter at every one.
** Without a host set nothing changes. With one, the recorder also follows the lookups of luaJIT_setindex; the
** compiled code repeats their tests, so a member that is replaced or added later is found as the interpreter finds it.
**
** 'call' is RESULT call(const void *self, ARG arg) in the usual calling convention of C. ARG: const void * (an object),
** int or const char *; what the function does not take is not passed. RESULT: for numbers a double, for false or true
** a double 0 or 1, and NaN means "ask the interpreter": the function is then called in the usual way, errors included.
** For texts a const char * that stays valid until it is copied, and NULL means that.
** It is called while recording and may be called once more than the script does, so it must only read; it must not use
** Lua, raise an error or let an exception out: there is compiled code above it that nobody can unwind. */
typedef struct luaJIT_HostFunction {
  lua_CFunction dispatch;	/* The C function of the closures that are this function ... */
  const void *key;		/* ... and what lua_touserdata() gives for their first upvalue. */
  void (*call)(void);
  const void *klass;		/* Class of all its objects, as it stands in the userdata at class_ofs. */
  char result;			/* n = number, b = false or true, s = text. */
  char args[3];			/* o = object, i = whole number, s = string. The first one is self.
				** - = given, but 'call' does not get it: the name, which functions of properties get. */
} luaJIT_HostFunction;
typedef struct luaJIT_Host {
  const luaJIT_HostFunction *func;
  int nfunc;
  /* Where the userdata of objects hold: pointer to the object, pointer to the class, and the reference (int) of the
  ** table of the object's own members or no_table. What 'find' plans must depend on the last two only. */
  int object_ofs, class_ofs, table_ofs, no_table;
  int object_slots;		/* Bit per luaJIT_setindex slot that serves such userdata. Others: one plan per userdata. */
} luaJIT_Host;
/* The host must stay as it is until another or NULL is set. Throws all traces away and gives those a new chance that
** were given up. Returns 0 if it cannot do that now (inside a finalizer). */
LUA_API int luaJIT_sethost(lua_State *L, const luaJIT_Host *host);
/* What stopped the recorder: C function with its first upvalue, or the name of a field (function is NULL then).
** i counts from 0; returns 0 behind the last. In no order. */
LUA_API int luaJIT_hoststop(lua_State *L, int i, lua_CFunction *function, const void **key, const char **field,
			    unsigned int *count);
/* Sets a parameter of jit.opt (maxtrace, maxmcode, ...) and returns the old value, -1 if there is none of that name. */
LUA_API int luaJIT_param(lua_State *L, const char *name, int value);

/* lua_newuserdata for memory that needs no finalizer: __gc of its metatable is never called. The collector
** then frees it like a table, in one cycle instead of two and without walking over it in the atomic phase. */
LUA_API void *luaJIT_newuserdata_plain(lua_State *L, size_t size);

/* For a host that decides itself when the collector works (console variable lua_gc_pace).
** luaJIT_gc_work does steps worth about `work` (roughly bytes marked; 10 per object swept, 100 per finalizer).
** flags: 1 = may begin a new cycle, 2 = may run the atomic phase, which cannot be interrupted,
** 4 = no finalizers: nothing of the host is called, so another thread may do it while the state's own is outside Lua.
** Returns 0 = there is more to do, 1 = no cycle is running, 2 = stopped before the atomic phase or a finalizer.
** luaJIT_gc_headroom: allocations set off no step of their own until `bytes` more are in use. After that
** the collector works by itself again as usual.
** luaJIT_gc_live: KB that survived the last cycle, without what was made while it ran. Valid while none is running. */
LUA_API int luaJIT_gc_work(lua_State *L, unsigned int work, int flags);
LUA_API void luaJIT_gc_headroom(lua_State *L, unsigned int bytes);
LUA_API unsigned int luaJIT_gc_live(lua_State *L);

/* What a state allocates and what its garbage collector does. Measuring only. */
typedef struct luaJIT_GCCount {
  unsigned long long bytes;		/* Everything allocated, also growing tables and stacks. */
  unsigned long long str, str_bytes;	/* New strings (known ones cost nothing). */
  unsigned long long func, func_bytes;	/* Closures. */
  unsigned long long tab, tab_bytes;	/* Tables, without their hash part. */
  unsigned long long udata, udata_bytes;	/* Userdata, all kinds. */
  unsigned long long udata_plain;	/* Those of luaJIT_newuserdata_plain. */
  /* Ticks of the given clock. [0] = steps an allocation set off inside a script call, [1] = asked for (lua_gc). */
  unsigned long long steps[2], step_ticks[2], step_max[2];
  unsigned long long atomics[2], atomic_ticks[2], atomic_max[2];
  unsigned long long cycles;		/* Collections finished. */
  unsigned long long walked;		/* Userdata looked at for finalizers, all in the atomic phase. */
  int asked;				/* Internal. */
} luaJIT_GCCount;
/* Adds to *count from now on, one state at a time. NULL stops. */
LUA_API void luaJIT_gc_count(lua_State *L, luaJIT_GCCount *count, unsigned long long (*clock)(void));

/* Enforce (dynamic) linker error for version mismatches. Call from main. */
LUA_API void LUAJIT_VERSION_SYM(void);

#endif
