/*
** Userdata handling.
** Copyright (C) 2005-2026 Mike Pall. See Copyright Notice in luajit.h
*/

#define lj_udata_c
#define LUA_CORE

#include "lj_obj.h"
#include "lj_gc.h"
#include "lj_udata.h"

GCudata *lj_udata_new(lua_State *L, MSize sz, GCtab *env)
{
  GCudata *ud = lj_mem_newt(L, sizeof(GCudata) + sz, GCudata);
  global_State *g = G(L);
  lj_gc_countobj(g, udata, sizeof(GCudata) + sz);
  newwhite(g, ud);  /* Not finalized. */
  ud->gct = ~LJ_TUDATA;
  ud->udtype = UDTYPE_USERDATA;
  ud->len = sz;
  /* NOBARRIER: The GCudata is new (marked white). */
  setgcrefnull(ud->metatable);
  setgcref(ud->env, obj2gco(env));
  /* Chain to userdata list (after main thread). */
  setgcrefr(ud->nextgc, mainthread(g)->nextgc);
  setgcref(mainthread(g)->nextgc, obj2gco(ud));
  return ud;
}

/* Userdata without a finalizer. Lives in the list of all other objects, which
** lj_gc_separateudata() does not walk. So it is never marked as finalized and
** the sweep phase frees it as soon as it is dead.
*/
GCudata *lj_udata_new_plain(lua_State *L, MSize sz, GCtab *env)
{
  GCudata *ud = (GCudata *)lj_mem_newgco(L, sizeof(GCudata) + sz);
  lj_gc_countobj(G(L), udata, sizeof(GCudata) + sz);
  if (LJ_UNLIKELY(lj_gc_counted != NULL) && lj_gc_counted_g == G(L))
    lj_gc_counted->udata_plain++;
  ud->gct = ~LJ_TUDATA;
  ud->udtype = UDTYPE_USERDATA;
  ud->len = sz;
  /* NOBARRIER: The GCudata is new (marked white). */
  setgcrefnull(ud->metatable);
  setgcref(ud->env, obj2gco(env));
  return ud;
}

void LJ_FASTCALL lj_udata_free(global_State *g, GCudata *ud)
{
  lj_mem_free(g, ud, sizeudata(ud));
}

