-- Script worker function: the "ignore by distance" rules of xr_combat_ignore.is_enemy
-- (Anomaly 1.5.x; the same block is in GAMMA's copy from Stealth Overhaul).
--
-- This file is not loaded by the game's script system. The engine loads it into
-- each script worker state (console: lua_workers 1..8). It sees no game objects,
-- no db.storage, no level.*: only the facts below, and it must not keep anything
-- between calls.
--
--   o, t   observer and target: read-only npc_row (src/xrGame/npc_frame.h)
--   pair   read-only pair_row
--   frame  read-only npc_frame_head
--
-- Facts the companion script lw_enemy_range.script publishes:
--   row.script[0]    1 community is "army", 2 community is "stalker",
--                    4 counts as a monster (community "zombied" or IsMonster),
--                    8 the object or its squad has a story id
--   frame.script[0]  level.get_time_hours()
--   frame.script[1]  level.rain_factor()
--   frame.script[2]  1 while xr_conditions.surge_started() is true
--   frame.script[3]  1 on level l01_escape
--   frame.script[15] 1 once the four above were published
--
-- Returns true when none of the distance rules says "ignore", false when one
-- does, nil when a fact is missing (the game's script then works it out itself).

local band = bit.band
local abs = math.abs

local function judge(o, t, pair, mem, frame)
	if frame.script[15] ~= 1 or band(o.script_set, 1) == 0 or band(t.script_set, 1) == 0 then
		return nil
	end

	local o_flags, t_flags = o.script[0], t.script[0]
	local hours, rain = frame.script[0], frame.script[1]
	local dx, dy, dz = o.pos[0] - t.pos[0], o.pos[1] - t.pos[1], o.pos[2] - t.pos[2]
	local dist = dx * dx + dy * dy + dz * dz

	-- In Cordon prevent stalker v military combat with distances greater than 60m
	-- (the original also tests comm == "stalker" and comm == "army", which is never true)
	if band(o_flags, 1) ~= 0 and band(t_flags, 2) ~= 0 then
		if frame.script[3] == 1 and dist >= 3600 then
			return false
		end
	end

	if t.kind == 1 then
		-- the player: 100m during night hours or heavy rain
		if (hours < 4 or hours > 19 or rain >= 0.4) and dist > 10000 then
			return false
		end
	elseif band(t_flags, 4) ~= 0 then
		-- mutants under ground or above ground, or 70m and more away
		if abs(dy) > 30 then
			return false
		end
		if dist > 4900 then
			return false
		end
	else
		if dist > 10000 then
			return false
		end
		if dist > 5625 and (rain > 0 or hours < 4 or hours > 19) then
			return false
		end
		if dist > 3600 then
			if frame.script[2] == 1 or rain >= 0.5 or band(o_flags, 8) ~= 0 or band(t_flags, 8) ~= 0 then
				return false
			end
		end
	end

	return true
end

return {
	kind = "enemy_range",
	version = 1,
	stateful = false,
	pairs = "enemy",
	max_age_ms = 200, -- the engine's own enemy cache keeps a verdict about as long
	judge = judge,
}
