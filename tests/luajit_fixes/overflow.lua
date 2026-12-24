-- Endless recursion in compiled code after an error handler that ran out of stack itself. 2.0.4 never comes back from it
-- (lj_vm_exit_handler grows a stack that must not grow any more, again and again); it must be an error each time.
jit.opt.start("hotloop=2", "hotexit=2")
local function show(...) local r = {...} for i = 1, select("#", ...) do r[i] = tostring(r[i]) end print(unpack(r)) end
local function try(f, ...) show(pcall(f, ...)) end
local function big(a) local b, c, d, e, f, g, h, i, j, k = a, a, a, a, a, a, a, a, a, a return big(a) + b + c + d + e + f + g + h + i + j + k end
print("handler", xpcall(big, function(e) return "H:" .. e .. " " .. (debug.traceback("", 1):match("overflow.lua") or "") end))
print("handler that overflows", (xpcall(big, function(e) return big(e) end)))
for i = 1, 3 do try(big) end
