# Friend in the line of fire, asked in the engine

`rx_ff.script` asks for every fighting NPC whether the actor or any online stalker stands between
its hand and its enemy, in a Lua loop over `db.OnlineStalkers`. This add-on replaces that loop
(`evaluator_dont_shoot:check_all_in_los`) by one call:

    id = npc_friend_in_fire_line(npc, enemy, db.actor, db.OnlineStalkers)   -- -1: nobody

Copy `gamedata` over the game's, or install it as a mod. Without the engine function it changes
nothing. `COMPARE = true` at the top runs both, keeps the script's answer and logs every difference.
A mod that replaces `rx_ff.script` with other rules of its own should not be combined with it.

The function uses the positions of the moment, not of the start of the frame, so the answer is the
script's. `tests/friend_fire` checks the geometry against a port of the script.
