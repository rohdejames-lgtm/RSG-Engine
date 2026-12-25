-- Script lane for visual_memory_manager.get_visible_value: "how much more does this NPC see of that object".
--
-- Runs in the engine's lane states (console: lua_lanes), not in the game's script state: no engine objects, no other script. It is the
-- arithmetic of gamma_perf_vision.script, in the same order, so the same number. What that function reads from other scripts is
-- published once a frame by zzzzzzzzzzz_gamma_perf_lanes.script; what it writes comes back as writes:
--   register 1 [observer id] = the id in vision_memory[observer]   (-1: a table this copy does not understand)
--   register 2 [0]           = the variable actor_marked
-- Returning nil means "ask the original".
local L = ...
local frame, fact, reg, write, add_reg = L.frame, L.fact, L.reg, L.write, L.add_reg
local alive, see, memory_time, threshold, luminocity_of, torch, time = L.alive, L.see, L.memory_time, L.threshold, L.luminocity, L.torch, L.time

-- The frame's numbers, read again when the scripts published new ones (slot 0 counts their syncs)
local stamp
local michiko, night, lights, light_inc, underground, k_memory, k_distance, k_velocity, k_weight, k_luminocity
local wei, crouch, player_id, player_torch, is_r1, pewpewmult, get_camo_k, jacketmult, divisor, night_factor

local function read_frame(now)
	stamp = now
	michiko, night, lights, light_inc, underground = frame(1) == 1, frame(2) == 1, frame(3), frame(4), frame(5) == 1
	k_memory, k_distance, k_velocity, k_weight, k_luminocity = frame(6), frame(7), frame(8), frame(9), frame(10)
	wei, crouch, player_id, player_torch, is_r1 = frame(11), frame(12), frame(13), frame(14) == 1, frame(15) == 1
	pewpewmult, get_camo_k, jacketmult, divisor, night_factor = frame(16), frame(17), frame(18), frame(19), frame(20)
end

-- _g.clamp
local function clamp(val, min, max)
	return (val < min and min) or (val > max and max) or val
end

return {
	kind = "visible",
	version = 1,
	miss_regs = { 1 },
	miss_keys = { 2, 0 },

	judge = function(id, who_id, time_delta, time_quant, luminocity, velocity_factor, velocity, distance, object_distance, always_visible_distance)
		local now = frame(0)
		if not now then return nil end
		if now ~= stamp then read_frame(now) end
		-- 1 stalker, 2 monster, 0 neither
		local class, who_class = fact(id, 0), fact(who_id, 0)
		local guard, marked = fact(id, 1), fact(id, 2)
		if not (class and who_class and guard and marked) then return nil end

		distance = distance <= 0 and 0.00001 or distance

		-- light
		if is_r1 then
			luminocity = luminocity <= 0 and 0.0001 or luminocity
		else
			local who_lum = luminocity_of()
			luminocity = (who_lum + who_lum^0.5 + lights) / divisor
			if night then
				luminocity = michiko and clamp(((luminocity * 7)^3), 0.01, 0.99) or clamp((luminocity * night_factor)^1.6, 0.01, 0.99)
			end
		end
		luminocity = luminocity + light_inc
		if underground then
			luminocity = luminocity + 0.35
		end
		if not is_r1 then
			local lit = luminocity
			if who_id == player_id and player_torch then
				lit = luminocity + 20 / object_distance
			end
			if object_distance <= 25 and distance > 90 and class == 1 then
				if torch() then
					lit = luminocity + 10 / object_distance
				end
			end
			luminocity = lit
		end

		-- camouflage and weight
		local camo = 1
		if get_camo_k > 0 and velocity == 0 and object_distance >= 30 then
			camo = clamp(get_camo_k / 20 * (1 - object_distance * 0.01), 0.02, 1.0)
		end
		local odw = 1.1 - 0.02 * object_distance
		local obj_dist_w = odw > 0.01 and odw or 0.01

		-- observer
		local danger, scheme, memory = 1, 1, 0
		local actor_marked -- nil: this call leaves the variable as it is, and reads it
		if alive(0) then
			if class == 1 then
				danger = time_quant * 2
			elseif class == 2 then
				danger = 0.003 / time_quant
			end
			if guard == 1 then
				scheme = 0.5
			end

			if who_class ~= 0 and alive(1) then
				local seen = reg(1, id)
				if seen == nil or seen == -1 then return nil end
				seen = seen == who_id
				if see() then
					if not seen then
						if not write(1, id, who_id) then return nil end
					end
				elseif seen then
					local mem_time = (time() - memory_time()) * 0.001
					local mem_time_factor = 7.5 * (1 / mem_time)^2
					memory = k_memory * mem_time_factor * threshold()
				end
				actor_marked = marked == 1 and 50000 or 0
				if not write(2, 0, actor_marked) then return nil end
			end
		end
		memory = (memory > 0.01) and memory or 0

		local eq_dist = ((distance - object_distance / 1.15) / distance) * k_distance
		local lum_dist = (distance - object_distance / 1.35) / distance
		local Velocity = (1 + velocity_factor * velocity) * k_velocity
		local wnj = wei * jacketmult * obj_dist_w * k_weight
		local weight = wnj > 1 and wnj or 1
		local Luminocity = (33 * luminocity * lum_dist + pewpewmult) * k_luminocity
		if actor_marked then
			return Luminocity * Velocity * eq_dist * weight * crouch * danger * camo * scheme + memory + actor_marked
		end
		-- The variable as the call before this one left it, added when the answer is used
		add_reg(2, 0)
		return Luminocity * Velocity * eq_dist * weight * crouch * danger * camo * scheme + memory
	end,
}
