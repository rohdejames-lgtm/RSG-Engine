# Scripts that keep an object the game has removed

A script gets a `game_object` in a callback, keeps it in a table, a timer or a closure, and uses it when the NPC is gone. Nothing in Lua stops it.

Before: `CGameObject::net_Destroy` freed the script object (`CScriptGameObject`), so `is_valid()` read freed memory. Then either the game crashed, or
`_G.COnLuaBindFatalError` saved the game, showed a dialog and paused it, and the call went on into nothing.

## Now

**The script object outlives the game object.** `CScriptGameObject::game_object_gone` empties it, marks it dead (`userdata_slot::set_dead`) and
keeps it until the Lua state is closed, which every load and level change does (`CScriptEngine::init`, which logs number and KB). Nobody counts the
pointers Lua holds, with `lua_object_cache` 0 there can be any number, so an earlier moment would be a guess. Only objects that scripts have seen have
one. It has 32 bytes without the allocator's share: 100,000 removed objects between two loads are 3.2 MB. This part cannot be switched off.

**Using it is an ordinary Lua error.** luabind looks at the object itself and at every argument of a class with virtual functions before the C++ function
runs (`detail::dead_arguments`): methods, overloads, properties, free functions, constructors. So functions without `SafeWrap` are covered too. The text:

    drx_da_main.script:3143: game_object:name: the script kept an object that the game has removed

`pcall` in a script catches it. If nobody does, the callback ends there, the log gets the text and the Lua stack once per place (then at the 10th, 100th
... time), and the engine goes on with the answer `nil`/`false`/0/"" or, where that would be harmful, with its own value (`luabind::answer_or`):
a hit counts as allowed, the engine's formula for visibility is used, accuracy, stance, price and artefact slots stay as they were.
`level.add_call`: a condition that failed is asked again in the next frame (it may be the queue of all time events or the emission loop), an action has run. All other errors in scripts are as fatal as before.

**Binders, evaluators, actions**: when the C++ part ends, the Lua object no longer points to it (`detail::forget_userdata`), so `self.object` is the same error.

`lua_dead_object_error 0` restores the report through `COnLuaBindFatalError` with the call going on. Default 1.

## Why the error is raised where it is

The release build has no C++ exceptions. LuaJIT raises its errors on x64 as structured exceptions, which run no destructors there and which `catch (...)`
does take. `class_rep::function_dispatcher` has such a `catch`, which reports and calls the function again. So the check only returns the number `dead_call`, and
`raise_dead` calls `luaL_error` behind the `try` blocks, when no C++ object is left in the frame.

## Not covered

- Structures that carry engine pointers and are copied into Lua (memory and danger objects, `entity_action`), physics shells, `cast_...()` results, UI
  windows, server objects.
- C++ code that keeps a `CScriptGameObject*` itself and calls `object()` on it: it is no longer freed memory, but the reference is null.
- A listener that fails ends the round of `axr_main.make_callback` for the listeners behind it, each time, as any Lua error would.

Tests: `tests/dead_objects/run.sh`.
