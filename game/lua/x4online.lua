local X = {}
X4Online = X
X.version = 1
X.pipe = "x4online"
X.defaultPipe = X.pipe
X.handlers = {}
X.stats = { inMsgs = 0, inBytes = 0, outMsgs = 0, outBytes = 0, largestIn = 0 }
X.held = {}

local ffi = require("ffi")
local SLOTS = 8
local MAX_PER_FRAME = 1000
local RETRY_S = 2

local B = nil
local tried = {}
local frame = 0

local function log(s)
  DebugError("[X4Online] " .. s)
end

local function toMD(control, value)
  if X.gateClosed then
    local okg, g = pcall(B.frameGate)
    if okg and g == 0 then return end
    X.gateClosed = false
  end
  AddUITriggeredEvent("X4Online", control, value)
end

local function now()
  if type(getElapsedTime) == "function" then
    return getElapsedTime()
  end
  return frame / 60
end

local DLL = { "extensions\\x4_online\\x4online_pipe.dll", ".\\extensions\\x4_online\\x4online_pipe.dll" }

local function fromModule(m, via, path)
  return { open = m.open, read = m.read, write = m.write, close = m.close, cmdline = m.cmdline, via = via, path = path,
           version = type(m.version) == "function" and m.version() or nil,
           ownerStatus = m.owner_status, ownerBegin = m.owner_begin, ownerEnd = m.owner_end,
           factionIllegal = m.faction_illegal, illegalStatus = m.illegal_status, setSectorPos = m.set_sector_pos, setposState = m.setpos_state,
           beat = m.beat, clock = m.clock, dumpNow = m.dump_now, dumpDir = m.dump_dir, replaying = m.replaying,
           watchOwner = m.watch_owner, saves = m.saves, chainCheck = m.chain_check, frameGate = m.frame_gate,setIDCode = m.set_idcode, dockStatus = m.dock_status,
           saveGuard = m.save_guard, saveGuardMark = m.save_guard_mark,
           dockAllow = m.dock_allow and function(id, on) return m.dock_allow(id, on and 1 or 0) end or nil,
           ordersHook = m.orders_hook, ordersWatch = m.orders_watch, ordersTake = m.orders_take, ordersStatus = m.orders_status,
           freeze = m.freeze and function(id, on) return m.freeze(id, on and 1 or 0) end or nil, freezeStatus = m.freeze_status,
           birthsArm = m.births_arm, birthsTake = m.births_take, birthsStatus = m.births_status,
           offersInstall = m.offers_install, offersHold = m.offers_hold, offersClear = m.offers_clear, offersStatus = m.offers_status,
           offersPass = m.offers_pass,
           fwdInstall = m.fwd_install, fwdOn = m.fwd_on, fwdHold = m.fwd_hold, fwdClear = m.fwd_clear, fwdTake = m.fwd_take,
           fwdStatus = m.fwd_status, fwdPass = m.fwd_pass, fwdProtos = m.fwd_protos,
           turretTarget = m.turret_target, turretSet = m.turret_set, turretFollow = m.turret_follow, turretStatus = m.turret_status,
           keysBlock = m.keys_block, keysStatus = m.keys_status, keysSelftest = m.keys_selftest, killBy = m.kill_by,
           listsInstall = m.lists_install, listsHide = m.lists_hide, listsRaw = m.lists_raw, listsStatus = m.lists_status, listsClear = m.lists_clear,
           ordshowInstall = m.ordshow_install, ordshowSet = m.ordshow_set, ordshowClear = m.ordshow_clear, ordshowStatus = m.ordshow_status,
           nodmgSet = m.nodmg_set, nodmgClear = m.nodmg_clear, nodmgEvents = m.nodmg_events, nodmgStatus = m.nodmg_status,
           attacked = m.attacked, attackedCount = m.attacked_count }
end

local function viaLoadlib()
  if type(package) ~= "table" or type(package.loadlib) ~= "function" then
    return nil, "loadlib: not available"
  end
  local last
  for _, p in ipairs(DLL) do
    local f, e = package.loadlib(p, "luaopen_x4online_pipe")
    if f then
      local ok, m = pcall(f)
      if ok and type(m) == "table" then
        return fromModule(m, "loadlib", p)
      end
      last = tostring(m)
    else
      last = tostring(e)
    end
  end
  return nil, "loadlib: " .. tostring(last)
end

local function viaRequire()
  if type(package) ~= "table" or type(package.cpath) ~= "string" then
    return nil, "require: package.cpath not available"
  end
  local old = package.cpath
  package.cpath = "extensions\\x4_online\\?.dll;.\\extensions\\x4_online\\?.dll;" .. old
  local ok, m = pcall(require, "x4online_pipe")
  package.cpath = old
  if ok and type(m) == "table" then
    return fromModule(m, "require", "package.cpath")
  end
  return nil, "require: " .. tostring(m)
end

local function viaFFI()
  if type(ffi.load) ~= "function" then
    return nil, "ffi.load: not available"
  end
  pcall(ffi.cdef, [[
    int xo_version(void);
    unsigned int xo_error(void);
    const char *xo_command_line(void);
    int xo_open(const char *name);
    int xo_read_alloc(int slot, char **out);
    void xo_free(char *p);
    int xo_write(int slot, const char *data, int len);
    void xo_close(int slot);
    int xo_owner_status(const char **why);
    int xo_owner_begin(unsigned long long id, int kind);
    int xo_owner_end(void);
    int xo_faction_illegal(unsigned long long id, const char *wareid, int illegal);
    int xo_illegal_status(const char **why);
    int xo_set_sector_pos(unsigned long long id, unsigned long long sector, float x, float y, float z, float yaw, float pitch, float roll);
    void xo_beat(void);
    double xo_clock(void);
    int xo_dump_now(const char *kind);
    const char *xo_dump_dir(void);
    int xo_watch_owner(unsigned long long id);
    int xo_set_idcode(unsigned long long id, const char *code);
    int xo_dock_allow(unsigned long long id, int on);
    int xo_dock_status(int *asked, int *granted);
    int xo_save_count(void);
    int xo_save_cycles(void);
    int xo_save_hooked(void);
    int xo_chain_check(char *out, int outlen, long long *containers, int *us);
  ]])
  local last
  for _, p in ipairs(DLL) do
    local ok, lib = pcall(ffi.load, p)
    if ok then
      local okv, v = pcall(function() return lib.xo_version() end)
      if okv then
        local out = ffi.new("char*[1]")
        local function err()
          return "error " .. tostring(lib.xo_error())
        end
        return {
          via = "ffi", path = p, version = v,
          open = function(name)
            local s = lib.xo_open(name)
            if s < 0 then return nil, err() end
            return s
          end,
          read = function(s)
            local n = lib.xo_read_alloc(s, out)
            if n < 0 then return nil, err() end
            if n == 0 then return nil end
            local m = ffi.string(out[0], n)
            lib.xo_free(out[0])
            return m
          end,
          write = function(s, m)
            if lib.xo_write(s, m, #m) < 0 then return nil, err() end
            return true
          end,
          close = function(s) lib.xo_close(s) end,
          cmdline = function() return ffi.string(lib.xo_command_line()) end,
          beat = (v or 0) >= 6 and function() lib.xo_beat() end or nil,
          clock = pcall(function() return lib.xo_clock end) and function() return lib.xo_clock() end or nil,
          dumpNow = (v or 0) >= 6 and function(kind) return lib.xo_dump_now(kind) == 1 end or nil,
          dumpDir = (v or 0) >= 6 and function() return ffi.string(lib.xo_dump_dir()) end or nil,
          watchOwner = (v or 0) >= 6 and function(id) return id and id > 0 and lib.xo_watch_owner(id) == 1 end or nil,
          setIDCode = (v or 0) >= 7 and function(id, code) return id and id > 0 and lib.xo_set_idcode(id, tostring(code)) == 1 end or nil,
          dockAllow = (v or 0) >= 8 and function(id, on) return id and id > 0 and lib.xo_dock_allow(id, on and 1 or 0) == 1 end or nil,
          dockStatus = (v or 0) >= 8 and function()
            local a, g = ffi.new("int[1]"), ffi.new("int[1]")
            local st = lib.xo_dock_status(a, g)
            return st, a[0], g[0]
          end or nil,
          saves = (v or 0) >= 6 and function() return lib.xo_save_count(), lib.xo_save_cycles(), lib.xo_save_hooked() end or nil,
          chainCheck = (v or 0) >= 19 and function()
            local buf, n, us = ffi.new("char[1024]"), ffi.new("long long[1]"), ffi.new("int[1]")
            local r = lib.xo_chain_check(buf, 1024, n, us)
            return r, ffi.string(buf), tonumber(n[0]), us[0]
          end or nil,
          ownerStatus = function()
            local why = ffi.new("const char*[1]")
            local r = lib.xo_owner_status(why)
            return r == 1, why[0] ~= nil and ffi.string(why[0]) or ""
          end,
          ownerBegin = function(id, kind) return id and id > 0 and lib.xo_owner_begin(id, kind) == 1 end,
          ownerEnd = function() return lib.xo_owner_end() == 1 end,
          factionIllegal = function(id, w, il) return (id and id > 0) and lib.xo_faction_illegal(id, w, il) or 0 end,
          setSectorPos = function(id, sec, x, y, z, yaw, pitch, roll)
            return lib.xo_set_sector_pos(id, sec, x, y, z, yaw, pitch, roll) == 1
          end,
          illegalStatus = function()
            local why = ffi.new("const char*[1]")
            local r = lib.xo_illegal_status(why)
            return r == 1, why[0] ~= nil and ffi.string(why[0]) or ""
          end,
        }
      end
      last = tostring(v)
    else
      last = tostring(lib)
    end
  end
  return nil, "ffi.load: " .. tostring(last)
end

local function loadPipe()
  for _, f in ipairs({ viaLoadlib, viaRequire, viaFFI }) do
    local b, e = f()
    if b then
      return b
    end
    tried[#tried + 1] = e
  end
end

X.slot = nil
X.wanted = false
X.nextTry = 0
X.lastError = nil

local function drop(reason)
  if X.slot then
    pcall(B.close, X.slot)
  end
  X.slot = nil
  X.nextTry = now() + 1
  log("disconnected from pipe " .. X.pipe .. ": " .. tostring(reason))
  toMD("Disconnected", tostring(reason))
end

local function versions()
  local game = type(GetVersionString) == "function" and tostring(GetVersionString()) or "?"
  local mods = {}
  if type(GetExtensionList) == "function" then
    for _, e in ipairs(GetExtensionList()) do
      if e.enabled then mods[#mods + 1] = tostring(e.id) .. "@" .. tostring(e.version) end
    end
  end
  table.sort(mods)
  return game, table.concat(mods, ",")
end

local function tryOpen()
  local s, e = B.open(X.pipe)
  if s then
    X.slot = s
    X.lastError = nil
    log("connected to pipe " .. X.pipe)
    toMD("Connected", X.pipe)
    X.send("hello|bridge " .. X.version)
    local ok, game, mods = pcall(versions)
    if ok then X.send("game|versions|" .. game .. "|" .. mods) end
    if X.gameLoaded then
      X.send("game|loaded")
    end
  else
    if e ~= X.lastError then
      log("cannot open pipe " .. X.pipe .. ": " .. tostring(e) .. " (retrying every " .. RETRY_S .. " s)")
    end
    X.lastError = e
    X.nextTry = now() + RETRY_S
  end
end

function X.connect(name)
  if not B then
    return false, "no pipe module"
  end
  if name == nil or name == "" then
    name = X.defaultPipe
  end
  if name ~= X.pipe and X.slot then
    drop("switching to pipe " .. name)
  end
  X.pipe = name
  X.wanted = true
  X.nextTry = 0
  return true
end

function X.disconnect()
  X.wanted = false
  if X.slot then
    drop("asked to disconnect")
  end
end

function X.isConnected()
  return X.slot ~= nil
end

function X.send(msg)
  if not X.slot then
    return false, "not connected"
  end
  local ok, e = B.write(X.slot, msg)
  if not ok then
    drop(e)
    return false, e
  end
  X.stats.outMsgs = X.stats.outMsgs + 1
  X.stats.outBytes = X.stats.outBytes + #msg
  return true
end

function X.on(channel, fn)
  X.handlers[channel] = fn
end

local function dispatch(m)
  local ch = m:match("^([%w_%.]+)|")
  local h = ch and X.handlers[ch]
  if h then
    local ok, e = pcall(h, m:sub(#ch + 2), m)
    if not ok then
      log("handler " .. ch .. " failed: " .. tostring(e))
    end
  else
    toMD("Message", m)
  end
end

function X.realClock()
  if B and B.clock then return B.clock() end
  return nil
end

X.frameHooks = {}
X.frameHookNames = {}
function X.onFrame(fn)
  X.frameHooks[#X.frameHooks + 1] = fn
  local name = "hook" .. #X.frameHooks
  pcall(function()
    local i = debug.getinfo(fn, "S")
    if i and i.short_src then name = tostring(i.short_src):match("([%w_]+)%.%w+$") or tostring(i.short_src); name = name .. ":" .. tostring(i.linedefined) end
  end)
  X.frameHookNames[#X.frameHooks] = name
end

local OWNER_KIND = { container = 0, controllable = 1 }
X.ownerStats = { calls = 0, refused = 0, failed = 0 }
function X.ownerReady()
  if not (B and B.ownerStatus) then return false, "bridge without the owner swap (version " .. tostring(B and B.version) .. ")" end
  local ok, ready, why = pcall(B.ownerStatus)
  if not ok then return false, tostring(ready) end
  return ready == true, why
end
function X.asOwner(id, kind, fn)
  if not (B and B.ownerBegin) then return false, "no owner swap" end
  local okb, swapped = pcall(B.ownerBegin, tonumber(id) or 0, OWNER_KIND[kind] or 0)
  if not (okb and swapped) then
    X.ownerStats.refused = X.ownerStats.refused + 1
    return false, okb and "not swapped (not ready, or not found as a " .. tostring(kind) .. ")" or tostring(swapped)
  end
  local ok, r = pcall(fn)
  pcall(B.ownerEnd)
  X.ownerStats.calls = X.ownerStats.calls + 1
  if not ok then X.ownerStats.failed = X.ownerStats.failed + 1 end
  return ok, r
end

function X.factionIllegal(id, w, illegal)
  if not (B and B.factionIllegal) then return 0 end
  local ok, r = pcall(B.factionIllegal, tonumber(id) or 0, tostring(w), illegal and 1 or 0)
  return ok and tonumber(r) or 0
end
RegisterEvent("X4Online.WatchOwner", function(_, comp)
  if not (B and B.watchOwner) then return end
  local ok, r = pcall(B.watchOwner, tonumber(ConvertStringTo64Bit(tostring(comp))) or 0)
  log("owner watch on " .. tostring(comp) .. ": " .. tostring(ok and r))
end)
RegisterEvent("X4Online.SetIDCodes", function()
  if not (B and B.setIDCode) then return end
  local ok, list = pcall(GetNPCBlackboard, X.playerEntity(), "$x4o_idcodes")
  if not ok or type(list) ~= "table" then return end
  local n, refused = 0, 0
  for _, e in ipairs(list) do
    local s, c = e["$s"] or e.s, e["$c"] or e.c
    local okc, r = pcall(B.setIDCode, tonumber(ConvertStringTo64Bit(tostring(s))) or 0, tostring(c or ""))
    if okc and r then n = n + 1 else refused = refused + 1 end
  end
  log("ID codes: " .. n .. " set, " .. refused .. " refused")
end)
X.keys = {}
local function compText(c)
  local s = tostring(c):gsub("U?LL$", "")
  return (tostring(ConvertStringTo64Bit(s)):gsub("U?LL$", ""))
end
RegisterEvent("X4Online.Keys", function()
  for _, e in ipairs(X.drain("$x4o_keys")) do
    local s, k = e["$s"] or e.s, e["$k"] or e.k
    if s then
      X.keys[compText(s)] = (k and k ~= "") and tostring(k) or nil
      if k and k ~= "" and X.rekeyJournal then X.rekeyJournal(s, tostring(k)) end
    end
  end
end)
function X.keyOf(c, code, macro)
  local k = c and X.keys[compText(c)]
  if k then return k end
  if c and (code == nil or macro == nil) then
    local ok, cc, mm = pcall(GetComponentData, ConvertStringToLuaID(tostring(c)), "idcode", "macro")
    if ok then code, macro = cc, mm end
  end
  return tostring(code or "") .. "|" .. tostring(macro or "")
end

X.turret = {
  ready = function() return B ~= nil and B.turretTarget ~= nil end,
  target = function(id) if B and B.turretTarget then return B.turretTarget(id) end end,
  set = function(id, t) return B and B.turretSet and B.turretSet(id, t or 0) or false end,
  follow = function(ship, t, on) return B and B.turretFollow and B.turretFollow(ship, t or 0, on and 1 or 0) or false end,
  status = function() if B and B.turretStatus then return B.turretStatus() end end,
}
RegisterEvent("X4Online.DockAllow", function(_, comp)
  if not (B and B.dockAllow) then return end
  local ok, r = pcall(B.dockAllow, tonumber(ConvertStringTo64Bit(tostring(comp))) or 0, true)
  log("dock allow " .. tostring(comp) .. ": " .. tostring(ok and r))
end)
RegisterEvent("X4Online.DockDrop", function(_, comp)
  if not (B and B.dockAllow) then return end
  pcall(B.dockAllow, tonumber(ConvertStringTo64Bit(tostring(comp))) or 0, false)
end)
local function freezeOne(comp, on)
  local ok, r = false, false
  if B and B.freeze then ok, r = pcall(B.freeze, tonumber(ConvertStringTo64Bit(tostring(comp))) or 0, on) end
  local st, n, held, woken, _, why = X.freezeStats()
  log("freeze " .. tostring(comp) .. (on and " on: " or " off: ") .. tostring(ok and r) .. " (state " .. tostring(st) .. ", listed "
    .. tostring(n) .. ", held " .. tostring(held) .. ", woken " .. tostring(woken) .. "; " .. tostring(why) .. ")")
  local id = tonumber(ConvertStringTo64Bit(tostring(comp))) or 0
  local back = comp
  if id ~= 0 then
    local okc, c = pcall(ConvertStringToLuaID, string.format("%.0f", id))
    if okc and c then back = c end
  end
  pcall(AddUITriggeredEvent, "X4Online_Freeze", "Done", { entity = back, on = on and 1 or 0, ok = (ok and r == true) and 1 or 0 })
end
RegisterEvent("X4Online.Births", function(_, on)
  local want = (tonumber(on) or 0) ~= 0
  local was, st, why = -1, -1, "no births hook in this bridge"
  if B and B.birthsArm then
    local ok, w = pcall(B.birthsArm, want and 1 or 0)
    if ok then was = w end
    local ok2, s, _, _, _, t = pcall(B.birthsStatus)
    if ok2 then st, why = s, t end
  end
  X.birthsOn = want and st == 1
  log("births " .. (want and "on" or "off") .. ": state " .. tostring(st) .. ", was " .. tostring(was) .. " (" .. tostring(why) .. ")")
  pcall(AddUITriggeredEvent, "X4Online_Births", "Armed", { on = X.birthsOn and 1 or 0, state = st, text = tostring(why) })
end)
RegisterEvent("X4Online.OffersArm", function()
  local st, why = -1, "no held offers in this bridge"
  if B and B.offersInstall and B.offersClear then
    pcall(B.offersInstall)
    pcall(B.offersClear)
    local ok, s, _, _, t = pcall(B.offersStatus)
    if ok then st, why = s, t end
  end
  log("held offers: state " .. tostring(st) .. " (" .. tostring(why) .. ")")
  pcall(AddUITriggeredEvent, "X4Online_Offers", "Armed", { on = st == 1 and 1 or 0, state = st, text = tostring(why) })
end)
pcall(ffi.cdef, "typedef uint64_t UniverseID;")
pcall(ffi.cdef, "void UpdateProductionTradeOffers(UniverseID containerid);")
local function offersOne(comp, on)
  if not (B and B.offersHold) then return end
  local id = tonumber(ConvertStringTo64Bit(tostring(comp))) or 0
  if id == 0 then return end
  local ok, r = pcall(B.offersHold, id, on and 1 or 0)
  if on and not (ok and (r == 1 or r == 2)) then
    local _, _, _, why = X.offersStats()
    log("held offers: " .. tostring(comp) .. " refused (" .. tostring(r) .. "; " .. tostring(why) .. ")")
    local back = comp
    local okc, c = pcall(ConvertStringToLuaID, string.format("%.0f", id))
    if okc and c then back = c end
    pcall(AddUITriggeredEvent, "X4Online_Offers", "Refused", { station = back })
  else
    pcall(function() ffi.C.UpdateProductionTradeOffers(id) end)
  end
end
RegisterEvent("X4Online.OffersHold", function(_, comp) offersOne(comp, true) end)
RegisterEvent("X4Online.OffersFree", function(_, comp) offersOne(comp, false) end)
function X.offersStats()
  if not (B and B.offersStatus) then return nil end
  local ok, st, n, skipped, why = pcall(B.offersStatus)
  if not ok then return nil end
  return st, n, skipped, why
end
function X.offersClearing()
  if not (B and B.offersStatus) then return false end
  local ok, _, _, _, _, _, _, _, on = pcall(B.offersStatus)
  return ok and on == 1
end
function X.offersPass(id, ms)
  if not (B and B.offersPass) then return nil end
  if (tonumber(ms) or 0) > 0 and X.offersClearing() then
    pcall(function() ffi.C.UpdateProductionTradeOffers(id) end)
    return 2
  end
  local ok, r = pcall(B.offersPass, id, ms)
  if ok and r == 2 and (tonumber(ms) or 0) == 0 then pcall(function() ffi.C.UpdateProductionTradeOffers(id) end) end
  return ok and r or nil
end
RegisterEvent("X4Online.Freeze", function(_, comp) freezeOne(comp, true) end)
RegisterEvent("X4Online.Unfreeze", function(_, comp) freezeOne(comp, false) end)
function X.freezeStats()
  if not (B and B.freezeStatus) then return nil end
  local ok, st, n, held, woken, stale, why = pcall(B.freezeStatus)
  if not ok then return nil end
  return st, n, held, woken, stale, why
end
function X.ordersWatch(on)
  if not (B and B.ordersWatch) then return nil end
  local ok, was = pcall(B.ordersWatch, on)
  return ok and was or nil
end
function X.ordersTake()
  if not (B and B.ordersTake) then return nil end
  local ok, ev, dropped = pcall(B.ordersTake)
  if not ok then return nil end
  return ev, dropped
end
local QUEUE_STATE_DEFS = {
  "typedef uint64_t UniverseID;",
  "typedef struct { size_t queueidx; const char* state; const char* statename; const char* orderdef; size_t actualparams; bool enabled; bool isinfinite; bool issyncpointreached; bool istemporder; bool isoverride; } Order2;",
  "uint32_t GetNumOrders(UniverseID controllableid);",
  "uint32_t GetOrders2(Order2* result, uint32_t resultlen, UniverseID controllableid);",
  "size_t GetOrderQueueFirstLoopIdx(UniverseID controllableid, bool* isvalid);",
}
X.WATCH_FNS = {
  RemoveOrder2 = "rm", RemoveAllOrders = "rm", RemoveAllOrders2 = "rm",
  AdjustOrder = "state", SetOrderLoop = "state", ResetOrderLoop = "state", SetCurrentLoopOrder = "state",
  EnableOrder = "state", ResetOrder = "state",
}
local queueStateDeclared = false
function X.queueState(ship, curIdx)
  if not queueStateDeclared then
    for _, d in ipairs(QUEUE_STATE_DEFS) do pcall(ffi.cdef, d) end
    queueStateDeclared = true
  end
  local ok, st = pcall(function()
    local C, id = ffi.C, tonumber(ship) or 0
    local n = tonumber(C.GetNumOrders(id)) or 0
    local b = ffi.new("Order2[?]", math.max(1, n))
    n = tonumber(C.GetOrders2(b, n, id)) or 0
    local valid = ffi.new("bool[1]")
    local firstIdx = tonumber(C.GetOrderQueueFirstLoopIdx(id, valid)) or 0
    local s = { loop = valid[0] and 1 or 0, first = 0, cur = 0, en = {}, n = 0 }
    for i = 0, n - 1 do
      local o = b[i]
      local def = o.orderdef ~= nil and ffi.string(o.orderdef) or ""
      if not o.isoverride and def ~= "DockAt" and def ~= "Undock" then
        s.n = s.n + 1
        s.en[s.n] = o.enabled and 1 or 0
        local q = tonumber(o.queueidx)
        if s.loop == 1 and q == firstIdx then s.first = s.n end
        if curIdx and q == tonumber(curIdx) then s.cur = s.n end
      end
    end
    if s.loop == 1 and s.first == 0 and s.n > 0 then s.first = 1 end
    return s
  end)
  return ok and st or nil
end
function X.dockStats()
  if not (B and B.dockStatus) then return nil end
  local ok, st, a, g = pcall(B.dockStatus)
  if not ok then return nil end
  return st, a, g
end
function X.keysBlock(codes)
  if not (B and B.keysBlock) then return nil end
  local ok, n, h = pcall(B.keysBlock, codes or "")
  if not ok then return nil end
  return n, h
end
function X.keysStatus()
  if not (B and B.keysStatus) then return nil end
  local ok, n, s, h = pcall(B.keysStatus)
  if not ok then return nil end
  return n, s, h
end
function X.listsHide(kind, id, on)
  if not (B and B.listsHide) then return nil end
  local ok, n = pcall(B.listsHide, kind, tonumber(id) or 0, on and true or false)
  return ok and n or nil
end
function X.rawLists(fn)
  if not (B and B.listsRaw) then return fn() end
  local okW, was = pcall(B.listsRaw, 1)
  local r = { pcall(fn) }
  pcall(B.listsRaw, (okW and was) and 1 or 0)
  if not r[1] then error(r[2], 0) end
  return unpack(r, 2)
end
function X.listsClear()
  if B and B.listsClear then pcall(B.listsClear) end
end
function X.ordShow(id, def, dflt)
  if not (B and B.ordshowSet) then return nil end
  local ok, n = pcall(B.ordshowSet, tonumber(id) or 0, def or "", dflt)
  return ok and n or nil
end
function X.noDamageSet(id, on)
  if not (X.noDamage and B and B.nodmgSet) then return nil end
  local ok, r = pcall(B.nodmgSet, tonumber(id) or 0, on and 1 or 0)
  return ok and r or nil
end
function X.noDamageStatus()
  if not (B and B.nodmgStatus) then return nil end
  local ok, st, listed, dropped, area, events, other, why = pcall(B.nodmgStatus)
  if not ok then return nil end
  return { state = st, listed = listed, dropped = dropped, area = area, events = events, other = other, why = why }
end
function X.ordShowStatus()
  if not (B and B.ordshowStatus) then return nil end
  local ok, hooked, named, swapped = pcall(B.ordshowStatus)
  if not ok then return nil end
  return { hooked = hooked, named = named, swapped = swapped }
end
function X.listsStatus()
  if not (B and B.listsStatus) then return nil end
  local ok, hooked, bl, tr, fr, removed = pcall(B.listsStatus)
  if not ok then return nil end
  return { hooked = hooked, bl = bl, tr = tr, fr = fr, removed = removed }
end

function X.killBy(id, killer, method)
  if not (B and B.killBy) then return nil end
  local ok, r = pcall(B.killBy, tonumber(id) or 0, tonumber(killer) or 0, tonumber(method) or 8)
  if not ok then return nil end
  return r
end
function X.attacked(id, attacker, method)
  if not (B and B.attacked) then return nil end
  local ok, r = pcall(B.attacked, tonumber(id) or 0, tonumber(attacker) or 0, tonumber(method) or 8)
  if not ok then return nil end
  return r
end
function X.attackedCount()
  if not (B and B.attackedCount) then return nil end
  local ok, n = pcall(B.attackedCount)
  return ok and n or nil
end
function X.saveStats()
  if not (B and B.saves) then return nil end
  local ok, n, c, h = pcall(B.saves)
  if not ok then return nil end
  return n, c, h
end
function X.saveGuardMark(text)
  if not (B and B.saveGuardMark) then return nil end
  local ok, n = pcall(B.saveGuardMark, tostring(text or ""))
  if not ok then return nil end
  X.saveGuardMarked = X.saveGuardMarked or n or 0
  log("save guard: test: mark " .. ((text or "") ~= "" and ("set to " .. tostring(text)) or "cleared") .. " (" .. tostring(n) .. " so far)")
  return n
end
RegisterEvent("X4Online.SaveGuardMark", function(_, text) X.saveGuardMark(text) end)
X.placeStats = { placed = 0, again = 0, still = 0, worst = 0 }
local placeReadBack
function X.canPlace() return B ~= nil and B.setSectorPos ~= nil end
function X.setSectorPos(id, sector, x, y, z, yaw, pitch, roll)
  if not (B and B.setSectorPos) then return false end
  local nid, nsec = tonumber(id) or 0, tonumber(sector) or 0
  local ok, r = pcall(B.setSectorPos, nid, nsec, x, y, z, yaw, pitch, roll)
  if not (ok and r == true) then
    if B.setposState and not X.setposOffSaid then
      local okS, off, n = pcall(B.setposState)
      if okS and off then
        X.setposOffSaid = true
        log("bridge: the direct placement is switched off after " .. tostring(n) .. " faults in X4's SetObjectSectorPos; no further call is made in this run of the game")
      end
    end
    return false
  end
  local S = X.placeStats
  S.placed = S.placed + 1
  if placeReadBack == nil then
    pcall(ffi.cdef, "typedef struct { float x; float y; float z; float yaw; float pitch; float roll; } UIPosRot;")
    pcall(ffi.cdef, "UIPosRot GetObjectPositionInSector(UniverseID objectid);")
    placeReadBack = pcall(function() return ffi.C.GetObjectPositionInSector end) or false
  end
  if placeReadBack then
    local okp, p = pcall(ffi.C.GetObjectPositionInSector, id)
    if okp and p then
      local d2 = (p.x - x) ^ 2 + (p.y - y) ^ 2 + (p.z - z) ^ 2
      if d2 > 2500 then
        S.again = S.again + 1
        local d = math.sqrt(d2)
        if d > S.worst then S.worst = d end
        local off, tries, trail = 0, 0, string.format("%.0f", d)
        repeat
          pcall(B.setSectorPos, nid, nsec, x, y, z, yaw, pitch, roll)
          tries = tries + 1
          local okq, q = pcall(ffi.C.GetObjectPositionInSector, id)
          off = (okq and q) and ((q.x - x) ^ 2 + (q.y - y) ^ 2 + (q.z - z) ^ 2) or 0
          trail = trail .. string.format(" %.0f", math.sqrt(off))
        until off <= 2500 or tries >= 5
        if tries > 1 then S.more = (S.more or 0) + tries - 1 end
        local okK, isDocked = pcall(GetComponentData, ConvertStringToLuaID(tostring(id)), "isdocked")
        if off > 2500 and okK and isDocked then
          S.docked = (S.docked or 0) + 1
        elseif off > 2500 then
          S.still = S.still + 1
          S.stillLog = S.stillLog or {}
          if #S.stillLog < 10 then
            local okD, nm, dk, hp, wr = pcall(GetComponentData, ConvertStringToLuaID(tostring(id)), "name", "isdocked", "hullpercent", "iswreck")
            S.stillLog[#S.stillLog + 1] = string.format("object %s (%s, docked %s, hull %s, wreck %s) to %.0f,%.0f,%.0f: off by (m) %s", tostring(id), tostring(okD and nm or "?"), tostring(dk), tostring(hp), tostring(wr), x, y, z, trail)
            log("placement still off after " .. tostring(tries + 1) .. " tries: " .. S.stillLog[#S.stillLog])
          end
        end
      end
    end
  end
  return true
end

function X.illegalReady()
  if not (B and B.illegalStatus) then return false, "bridge without faction illegal wares" end
  local ok, ready, why = pcall(B.illegalStatus)
  if not ok then return false, tostring(ready) end
  return ready == true, why
end

local function onUpdate()
  frame = frame + 1
  if B and B.beat then pcall(B.beat) end
  if X.chainEvery == nil and X.commandLine then
    X.chainEvery = (X.commandLine:find("-x4online_pipe", 1, true) or X.commandLine:find("-debug", 1, true)) and 600 or false
  end
  if B and B.chainCheck and X.chainEvery and frame % X.chainEvery == 0 and not X.chainOff then
    local ok, st, text, n, us = pcall(B.chainCheck)
    if not ok or st == -1 then
      X.chainOff = true
      log("script value chains: not watched (" .. tostring(ok and text or st) .. ")")
    elseif st == 0 and text ~= X.chainLast then
      X.chainLast = text
      log("=ERROR= " .. tostring(text) .. " (game time " .. tostring(type(GetCurrentGameTime) == "function" and GetCurrentGameTime() or "?") .. ")")
    elseif st == 1 and not X.chainSeen then
      X.chainSeen = true
      log(string.format("script value chains: watched, %d containers sound, walked in %d us", n or 0, us or 0))
    end
    if st == 1 and frame % 18000 == 0 then
      log(string.format("script value chains: %d containers sound, walked in %d us (%s)", n or 0, us or 0, tostring(text)))
    end
  end
  if B and B.saveGuard and frame % 60 == 0 then
    local ok, st, ns, nl, nt, text = pcall(B.saveGuard)
    if ok then
      local total = (ns or 0) + (nl or 0) + (nt or 0)
      if not X.saveGuardSaid then
        X.saveGuardSaid = true
        log("save guard: " .. (st == 1 and "on" or "off") .. " (" .. tostring(text) .. ")")
      end
      if total > (X.saveGuardN or 0) then
        X.saveGuardN = total
        log(string.format("=ERROR= save guard: %d strings, %d lists, %d tables released after a save listed them, written empty; the last: %s",
          ns or 0, nl or 0, nt or 0, tostring(text)))
      end
    end
    if X.saveGuardMarked and B.saveGuardMark then
      local okm, nm = pcall(B.saveGuardMark)
      if okm and (nm or 0) > X.saveGuardMarked then
        X.saveGuardMarked = nm
        log(string.format("save guard: test: %d marked strings written empty as stand-ins", nm))
      end
    end
  end
  if B and B.ownerEnd then
    local ok, was = pcall(B.ownerEnd)
    if ok and was then log("=ERROR= owner swap was still on at the next frame; put back") end
  end
  X.gateClosed = false
  if B and B.frameGate then
    local okg, g, off, moved = pcall(B.frameGate)
    if okg and g == 0 then
      X.gateClosed = true
      X.gateHeld = true
      if X.wanted and not X.slot and now() >= X.nextTry then tryOpen() end
      if X.slot then
        for _ = 1, MAX_PER_FRAME do
          local m, e = B.read(X.slot)
          if e then drop(e) break end
          if not m then break end
          local st = X.stats
          st.inMsgs = st.inMsgs + 1
          st.inBytes = st.inBytes + #m
          if #m > st.largestIn then st.largestIn = #m end
          X.held[#X.held + 1] = m
        end
      end
      return
    end
    if okg and X.gateHeld and not X.gateLogged then
      X.gateLogged = true
      log(string.format("frame gate: open after %d frames off the scripts' thread (the chains changed under %d of them); %d messages held",
        off or 0, moved or 0, #X.held))
    end
  end
  if B and B.ordersTake and frame % 15 == 0 then
    local ok, ev = pcall(B.ordersTake)
    if ok and type(ev) == "table" and #ev > 0 then
      local ships, order = {}, {}
      for _, e in ipairs(ev) do
        local f = tostring(e.fn)
        local kind = X.WATCH_FNS[f]
        if e.ok ~= false and e.id and kind then
          local key = type(e.id) == "number" and string.format("%.0f", e.id) or tostring(e.id)
          local s = ships[key]
          if not s then
            s = { fn = f, seq = e.seq }
            ships[key] = s
            order[#order + 1] = key
          end
          if kind == "state" then
            s.state = true
            if f == "SetCurrentLoopOrder" then s.cur = e.idx end
          end
        end
      end
      for _, key in ipairs(order) do
        local s = ships[key]
        local okc, ship = pcall(ConvertStringToLuaID, key)
        if okc then
          local p = { ship = ship, fn = s.fn, seq = s.seq }
          if s.state then p.st = X.queueState(key, s.cur) end
          pcall(AddUITriggeredEvent, "X4Online_Orders", "Watch", p)
        end
      end
    end
  end
  if X.birthsOn and B and B.birthsTake then
    local ok, ev, dropped, other = pcall(B.birthsTake)
    if ok and type(ev) == "table" then
      for _, e in ipairs(ev) do
        local key = string.format("%.0f", e.id or 0)
        local okc, obj = pcall(ConvertStringToLuaID, key)
        local sec, killer = nil, nil
        if (e.sector or 0) ~= 0 then pcall(function() sec = ConvertStringToLuaID(string.format("%.0f", e.sector)) end) end
        if (e.killer or 0) ~= 0 then pcall(function() killer = ConvertStringToLuaID(string.format("%.0f", e.killer)) end) end
        pcall(AddUITriggeredEvent, "X4Online_Births", "Ev", { obj = okc and obj or nil, key = key, kind = e.kind, cls = e.cls,
          state = e.state, depth = e.depth, sector = sec, method = e.method, killer = killer, seq = e.seq })
      end
      if (dropped or 0) > 0 or (other or 0) > 0 then
        X.birthsLost = (X.birthsLost or 0) + (dropped or 0)
        X.birthsOther = (X.birthsOther or 0) + (other or 0)
      end
    end
  end
  local rc = B and B.clock
  local lp = X.lprof
  if #X.frameHooks > 0 then
    local t = now()
    for i, fn in ipairs(X.frameHooks) do
      local h0 = lp and rc and rc()
      local ok, e = pcall(fn, t)
      if h0 then
        local k = X.frameHookNames[i] or ("hook" .. i)
        lp.hooks[k] = (lp.hooks[k] or 0) + (rc() - h0) * 1000
      end
      if not ok then
        log("frame hook failed: " .. tostring(e))
      end
    end
  end
  if not B then
    return
  end
  if X.wanted and not X.slot and now() >= X.nextTry then
    tryOpen()
  end
  if #X.held > 0 then
    local held, n = X.held, math.min(#X.held, MAX_PER_FRAME)
    for i = 1, n do dispatch(held[i]) end
    local rest = {}
    for i = n + 1, #held do rest[#rest + 1] = held[i] end
    X.held = rest
    return
  end
  if X.slot then
    for _ = 1, MAX_PER_FRAME do
      local m, e = B.read(X.slot)
      if e then
        drop(e)
        break
      end
      if not m then
        break
      end
      local st = X.stats
      st.inMsgs = st.inMsgs + 1
      st.inBytes = st.inBytes + #m
      if #m > st.largestIn then
        st.largestIn = #m
      end
      dispatch(m)
      if not X.slot then
        break
      end
    end
  end
end

X.session = { slot = 0, role = "none" }
X.netHandlers = {}
X.wire = X4OnlineWire
X.mdKeyPrefix = ""

function X.onNet(channel, fn)
  X.netHandlers[channel] = fn
end

function X.netSend(to, channel, body)
  return X.send("net|" .. tostring(to) .. "|" .. channel .. "|" .. (body or ""))
end

function X.netSendRecord(to, channel, value)
  local json, e = X.wire.encode(value)
  if not json then
    log("record for " .. channel .. " not sent: " .. tostring(e))
    return false, e
  end
  return X.netSend(to, "@" .. channel, json)
end

X.playerEntity = function()
  if not X.cPlayer then
    pcall(ffi.cdef, "typedef uint64_t UniverseID; UniverseID GetPlayerID(void);")
    X.cPlayer = true
  end
  local ok, id = pcall(function() return ConvertStringTo64Bit(tostring(ffi.C.GetPlayerID())) end)
  return ok and id or nil
end
function X.drain(name)
  local pe = X.playerEntity()
  local ok, v = pcall(GetNPCBlackboard, pe, name)
  if not ok or type(v) ~= "table" then return {} end
  pcall(SetNPCBlackboard, pe, name, 0)
  if v[1] == nil and next(v) ~= nil then return { v } end
  return v
end

local function entryOf(t, n)
  if type(t) ~= "table" then return nil end
  return t[n] or t[tostring(n)] or t["$" .. tostring(n)]
end

local function field(t, k)
  if type(t) ~= "table" then return nil end
  local v = t[k]
  if v == nil then v = t["$" .. k] end
  return v
end

local function numbersOf(v, depth)
  if type(v) ~= "table" or depth > 12 then return v end
  local tk = v["$t"] ~= nil and "$t" or (v.t ~= nil and "t" or nil)
  if tk and v[tk] == "x" then
    local sk = v["$s"] ~= nil and "$s" or "s"
    local n = type(v[sk]) == "string" and v[sk]:match("^%s*%-?%d+%.?%d*%s*$") and tonumber(v[sk])
    if n then
      v[tk] = "f"
      v[tk == "$t" and "$v" or "v"] = n
      return v
    end
  end
  for k, x in pairs(v) do
    if type(x) == "table" then v[k] = numbersOf(x, depth + 1) end
  end
  return v
end
X.numbersOf = function(v) return numbersOf(v, 0) end

RegisterEvent("X4Online.NetData", function(_, n)
  local pid = X.playerEntity()
  local box = pid and type(GetNPCBlackboard) == "function" and GetNPCBlackboard(pid, "$x4o_out")
  local e = entryOf(box, tonumber(n) or n)
  if not e then
    log("record " .. tostring(n) .. " from MD not found on the blackboard")
    toMD("SendFailed", "record " .. tostring(n) .. " not found")
  else
    local ok, why = X.netSendRecord(field(e, "to"), tostring(field(e, "channel")), numbersOf(X.wire.fromMD(field(e, "data")), 0))
    if not ok then toMD("SendFailed", tostring(why)) end
  end
  toMD("NetSent", tonumber(n) or n)
end)

X.on("session", function(body)
  local slot, role = body:match("^(%d+)|(%w+)")
  X.session.slot = tonumber(slot) or 0
  X.session.role = role or "none"
  log("session: slot " .. X.session.slot .. ", " .. X.session.role)
  toMD("Role", X.session.role)
  toMD("Session", X.session.slot)
end)

X.HOST_SLOT = 1
X.HOST_ONLY = { awr = true, hsv = true, jw = true, mn = true, mq = true, nd = true, nsl = true, own = true,
  pvr = true, rel = true, rss = true, shl = true, stb = true, stmr = true, stsh = true, stws = true, syh = true }
X.HOST_TO_JOINER = { mine = true, mny = true }
X.hostOnlyRefused = 0
X.hostOnlyBy = {}
local function fromHostOnly(channel, from)
  if from == X.HOST_SLOT then return true end
  if X.HOST_ONLY[channel] or (X.HOST_TO_JOINER[channel] and X.session.role ~= "host") then
    X.hostOnlyRefused = X.hostOnlyRefused + 1
    X.hostOnlyBy[channel] = (X.hostOnlyBy[channel] or 0) + 1
    if X.hostOnlyRefused <= 5 then log("record on " .. channel .. " from slot " .. from .. " dropped: only the host sends it") end
    return false
  end
  return true
end

X.on("net", function(body)
  local from, at, channel, rest = body:match("^(%d+)|(@?)([%w_%.]+)|(.*)$")
  if not from then
    return
  end
  from = tonumber(from)
  if not fromHostOnly(channel, from) then return end
  local lp, rc = X.lprof, B and B.clock
  local c0 = lp and rc and rc()
  local value
  if at == "@" then
    local e
    value, e = X.wire.decode(rest)
    if value == nil then
      log("record on @" .. channel .. " from slot " .. from .. " dropped: " .. tostring(e))
      return
    end
  end
  local c1 = c0 and rc()
  if c0 then
    local p = lp.net[channel] or { dec = 0, run = 0, n = 0, kb = 0 }
    lp.net[channel] = p
    p.dec, p.n, p.kb = p.dec + (c1 - c0) * 1000, p.n + 1, p.kb + #rest / 1024
    lp.open = { p = p, c = c1 }
  end
  local h = X.netHandlers[channel]
  if h then
    local ok, e
    if B and B.fwdPass then B.fwdPass(true) end
    if at == "@" then ok, e = pcall(h, value, from, rest) else ok, e = pcall(h, rest, from) end
    if B and B.fwdPass then B.fwdPass(false) end
    if not ok then
      log("net handler " .. channel .. " failed: " .. tostring(e))
    end
  elseif at == "@" then
    toMD("NetData", X.wire.toMD({ from = from, channel = channel, data = value }, X.mdKeyPrefix))
  else
    toMD("Net", { from = from, channel = channel, body = rest })
  end
  if c0 and lp.open then
    lp.open.p.run = lp.open.p.run + (rc() - lp.open.c) * 1000
    lp.open = nil
  end
end)

X.on("hello", function() end)
X.on("game", function() end)

local function ensureTxtPath()
  if type(package) == "table" and type(package.path) == "string" and not package.path:find("?.txt", 1, true) then
    package.path = package.path .. ";.\\?.txt"
  end
end

function X.load(mod)
  ensureTxtPath()
  local ok, e = pcall(require, mod)
  if ok then
    log("loaded " .. mod)
  else
    log("cannot load " .. mod .. ": " .. tostring(e))
  end
  return ok, e
end

local function autoload()
  if type(GetExtensionList) ~= "function" then
    log("autoload skipped: GetExtensionList is not available")
    return 0
  end
  if X.protectedUI then
    log("autoload skipped: Protected UI Mode is on")
    return 0
  end
  ensureTxtPath()
  local n = 0
  for _, ext in ipairs(GetExtensionList()) do
    if ext.enabled and ext.id then
      local mod = "extensions." .. ext.id .. ".x4online_autoload"
      local ok, e = pcall(require, mod)
      if ok then
        n = n + 1
        log("autoloaded " .. mod)
      elseif not tostring(e):find("not found", 1, true) then
        log("autoload " .. mod .. " failed: " .. tostring(e))
      end
    end
  end
  return n
end

local function status()
  local st = X.stats
  return string.format("version=%d module=%s connected=%s pipe=%s in=%d msgs %d bytes (largest %d) out=%d msgs %d bytes",
    X.version, B and (B.via .. " " .. tostring(B.path)) or "none", tostring(X.slot ~= nil), X.pipe,
    st.inMsgs, st.inBytes, st.largestIn, st.outMsgs, st.outBytes)
end

RegisterEvent("X4Online.Hello", function()
  X.gameLoaded = true
  if X.slot then
    X.send("game|loaded")
  end
  toMD("Ready", status())
  toMD("Role", X.session.role)
  toMD("Session", X.session.slot)
end)
RegisterEvent("X4Online.Status", function()
  toMD("Status", status())
end)
RegisterEvent("X4Online.Connect", function(_, name)
  local ok, e = X.connect((name ~= nil and name ~= "") and tostring(name) or nil)
  if not ok then
    toMD("Disconnected", tostring(e))
  end
end)
RegisterEvent("X4Online.Disconnect", function()
  X.disconnect()
end)
RegisterEvent("X4Online.Send", function(_, msg)
  local ok, e = X.send(tostring(msg))
  if not ok then
    toMD("SendFailed", tostring(e))
  end
end)
RegisterEvent("X4Online.Load", function(_, mod)
  local ok = X.load(tostring(mod))
  toMD(ok and "Loaded" or "LoadFailed", tostring(mod))
end)

X.fwdStats = { out = 0, inn = 0, done = 0, failed = 0, dropped = 0, last = "", answered = 0, replayed = 0, unanswered = 0,
  dup = 0, journaled = 0, journalSent = 0, stale = 0 }
local FWD_ANSWER_S = 2.5
local FWD_TRIES = 6
local FWD_OUT_MAX = 256
local FWD_DONE_MAX = 4096
local FWD_TYPES = {
  "typedef uint64_t UniverseID;", "typedef uint64_t FleetUnitID;", "typedef uint64_t BuildTaskID;",
  "typedef int32_t FightRuleID;", "typedef int32_t BlacklistID;", "typedef int32_t TradeRuleID;",
  "typedef struct { float x; float y; float z; float yaw; float pitch; float roll; } UIPosRot;",
  "typedef struct { const char* id; const char* name; bool active; } WeaponSystemInfo;",
  "typedef struct { UniverseID controllableid; FleetUnitID fleetunitid; int32_t groupindex; } CommanderInfo;",
  "typedef struct { FleetUnitID fleetunitid; const char* name; const char* idcode; const char* macro; BuildTaskID buildtaskid; UniverseID replacementid; } FleetUnitInfo;",
  "typedef struct { size_t queueidx; const char* state; const char* statename; const char* orderdef; size_t actualparams; bool enabled; bool isinfinite; bool issyncpointreached; bool istemporder; bool isoverride; } Order2;",
  "UniverseID GetContextByClass(UniverseID componentid, const char* classname, bool includeself);",
  "bool IsComponentClass(UniverseID componentid, const char* classname);",
  "UniverseID GetUpgradeSlotCurrentComponent(UniverseID destructibleid, const char* upgradetypename, size_t slot);",
  "size_t GetNumUpgradeSlots(UniverseID destructibleid, const char* macroname, const char* upgradetypename);",
  "CommanderInfo GetCommander(UniverseID controllableid, FleetUnitID fleetunitid);",
  "FleetUnitInfo GetFleetUnitInfo(FleetUnitID fleetunitid);",
  "uint32_t GetNumControllableSubordinateFleetUnits(UniverseID controllableid, int subordinategroupid);",
  "uint32_t GetControllableSubordinateFleetUnits(FleetUnitID* result, uint32_t resultlen, UniverseID controllableid, int subordinategroupid);",
  "uint32_t GetNumFleetUnitSubordinateFleetUnits(FleetUnitID fleetunitid, int subordinategroupid);",
  "uint32_t GetFleetUnitSubordinateFleetUnits(FleetUnitID* result, uint32_t resultlen, FleetUnitID fleetunitid, int subordinategroupid);",
  "uint32_t GetNumOrders(UniverseID controllableid);",
  "uint32_t GetOrders2(Order2* result, uint32_t resultlen, UniverseID controllableid);",
  "uint32_t GetNumObjectsWithSyncPoint(uint32_t syncid, bool onlyreached);",
  "uint32_t GetNumResearchModules(UniverseID containerid);",
  "uint32_t GetResearchModules(UniverseID* result, uint32_t resultlen, UniverseID containerid);",
}
local fwdDeclared = false
local function fwdDeclare()
  if fwdDeclared or not (B and B.fwdProtos) then return fwdDeclared end
  for _, d in ipairs(FWD_TYPES) do pcall(ffi.cdef, d) end
  for _, p in ipairs(B.fwdProtos() or {}) do pcall(ffi.cdef, p) end
  fwdDeclared = true
  return true
end

local function fwdResearchModules(station)
  local c, out = ffi.C, {}
  local n = tonumber(c.GetNumResearchModules(station)) or 0
  if n > 0 then
    local buf = ffi.new("UniverseID[?]", n)
    n = tonumber(c.GetResearchModules(buf, n, station)) or 0
    for j = 0, n - 1 do out[#out + 1] = tonumber(buf[j]) end
  end
  return out
end

local function fwdObj(id)
  local c = ffi.C
  local n = tonumber(id) or 0
  if n == 0 then return { z = 1 } end
  if c.IsComponentClass(n, "weapon") then
    local ship = c.GetContextByClass(n, "defensible", false)
    for _, t in ipairs({ "weapon", "turret" }) do
      local m = tonumber(c.GetNumUpgradeSlots(ship, "", t)) or 0
      for s = 1, m do
        if tonumber(c.GetUpgradeSlotCurrentComponent(ship, t, s)) == n then
          return { w = X.keyOf(ship), t = t, n = s }
        end
      end
    end
    return { lost = 1 }
  end
  if c.IsComponentClass(n, "sector") then
    local okm, mac = pcall(GetComponentData, ConvertStringToLuaID(tostring(n)), "macro")
    return { sec = okm and tostring(mac or "") or "" }
  end
  if not c.IsComponentClass(n, "ship") and not c.IsComponentClass(n, "station") then
    local st = tonumber(c.GetContextByClass(n, "station", false)) or 0
    if st ~= 0 then
      for j, m in ipairs(fwdResearchModules(st)) do
        if m == n then
          local so = fwdObj(st)
          return { r = so.k, c = so.c, m = so.m, n = j }
        end
      end
    end
  end
  local ok, code, macro = pcall(GetComponentData, ConvertStringToLuaID(tostring(n)), "idcode", "macro")
  return { k = X.keyOf(n, ok and code or nil, ok and macro or nil), c = ok and tostring(code or "") or "",
           m = ok and tostring(macro or "") or "" }
end

local fwdKinds, fwdNames
local function fwdKindsOf(fn)
  if not fwdKinds then
    if not (B and B.fwdProtos) then return nil end
    fwdKinds, fwdNames = {}, {}
    for _, p in ipairs(B.fwdProtos() or {}) do
      local name, params = tostring(p):match("([%w_]+)%s*%(([^)]*)%)")
      if name then
        local k, names = "", {}
        for t in (params .. ","):gmatch("([^,]*),") do
          t = t:gsub("^%s+", "")
          local pn = t:match("([%w_]+)%s*$")
          t = t:gsub("%s*[%w_]+%s*$", "")
          if t ~= "" then names[#names + 1] = pn or "" end
          if t == "UniverseID" then k = k .. "u"
          elseif t == "FleetUnitID" then k = k .. "F"
          elseif t == "const char*" then k = k .. "s"
          elseif t == "bool" then k = k .. "b"
          elseif t == "UIPosRot" then k = k .. "p"
          elseif t == "WeaponSystemInfo*" then k = k .. "w"
          elseif t ~= "" then k = k .. "n" end
        end
        fwdKinds[name], fwdNames[name] = k, names
      end
    end
  end
  return fwdKinds[fn], fwdNames[fn]
end

local FWD_ORDER_IDX = { orderidx = true, idx = true }

function X.fwdOrderIdx(orders, idx)
  idx = tonumber(idx) or 0
  if idx <= 0 then return idx end
  local before = 0
  for _, o in ipairs(orders or {}) do
    if o.orderdef == "Wait" and o.isoverride then
      local q = tonumber(o.queueidx) or 0
      if q == idx then return nil end
      if q < idx then before = before + 1 end
    end
  end
  return idx - before
end
local function fwdOrdersOf(ship)
  local c = ffi.C
  local n = tonumber(c.GetNumOrders(ship)) or 0
  local orders = {}
  if n > 0 then
    local buf = ffi.new("Order2[?]", n)
    n = tonumber(c.GetOrders2(buf, n, ship)) or 0
    for j = 0, n - 1 do
      orders[#orders + 1] = { queueidx = tonumber(buf[j].queueidx),
        orderdef = buf[j].orderdef ~= nil and ffi.string(buf[j].orderdef) or "", isoverride = buf[j].isoverride }
    end
  end
  return orders
end
local function fwdOrderIdxOn(ship, idx)
  return X.fwdOrderIdx(fwdOrdersOf(ship), idx)
end
local function fwdOrderDefAt(ship, idx)
  idx = tonumber(idx) or 0
  for _, o in ipairs(fwdOrdersOf(ship)) do
    if o.queueidx == idx then return o.orderdef end
  end
  return ""
end

X.fwdSync = { map = {}, used = {} }
function X.fwdSyncLocal(from, id, inUse)
  id = tonumber(id) or 0
  if id <= 0 then return id end
  local key = tostring(from) .. ":" .. id
  local l = X.fwdSync.map[key]
  if l then return l end
  for cand = 1, 1000 do
    if not X.fwdSync.used[cand] and not (inUse and inUse(cand)) then
      X.fwdSync.map[key], X.fwdSync.used[cand] = cand, key
      return cand
    end
  end
  return 0
end
local function fwdSyncInUse(id) return (tonumber(ffi.C.GetNumObjectsWithSyncPoint(id, false)) or 0) > 0 end

function X.fwdWsysParse(text)
  text = tostring(text or "")
  if text:sub(1, 1) == "!" then return nil end
  local list = {}
  for id, on in text:gmatch("([^:;]*):([01]);") do list[#list + 1] = { id = id, active = on == "1" } end
  return list
end
function X.fwdWsysArray(list)
  local n = #list
  local arr = ffi.new("WeaponSystemInfo[?]", math.max(n, 1))
  local keep = {}
  for j, w in ipairs(list) do
    keep[j] = ffi.new("char[?]", #w.id + 1, w.id)
    arr[j - 1].id = keep[j]
    arr[j - 1].active = w.active
  end
  return arr, n, keep
end

function X.fwdFleetPath(fu, api)
  local steps, cur = {}, fu
  for _ = 1, 32 do
    local ship, parent, g = api.commander(cur)
    if ship == 0 and parent == 0 then return nil end
    local m, code = api.info(cur)
    local o, found = 0, false
    for _, s in ipairs(api.children(ship, parent)) do
      local _, _, sg = api.commander(s)
      if sg == g and api.info(s) == m then
        o = o + 1
        if s == cur then found = true; break end
      end
    end
    if not found then return nil end
    table.insert(steps, 1, { g = g, m = m, c = code, o = o })
    if ship ~= 0 then return ship, steps end
    if parent == 0 then return nil end
    cur = parent
  end
  return nil
end
function X.fwdFleetFind(ship, steps, api)
  local s0, parent, cur = ship, 0, 0
  for _, st in ipairs(steps or {}) do
    local same, byCode = {}, {}
    for _, s in ipairs(api.children(s0, parent)) do
      local _, _, sg = api.commander(s)
      local m, code = api.info(s)
      if sg == st.g and m == st.m then
        same[#same + 1] = s
        if code == st.c then byCode[#byCode + 1] = s end
      end
    end
    cur = (#byCode == 1 and byCode[1]) or same[tonumber(st.o) or 0] or 0
    if cur == 0 then return 0 end
    s0, parent = 0, cur
  end
  return cur
end
local fwdFleetApi = {
  commander = function(fu)
    local ci = ffi.C.GetCommander(0, fu)
    return tonumber(ci.controllableid) or 0, tonumber(ci.fleetunitid) or 0, tonumber(ci.groupindex) or 0
  end,
  children = function(ship, unit)
    local c, out = ffi.C, {}
    local n = ship ~= 0 and c.GetNumControllableSubordinateFleetUnits(ship, -1) or c.GetNumFleetUnitSubordinateFleetUnits(unit, -1)
    n = tonumber(n) or 0
    if n > 0 then
      local buf = ffi.new("FleetUnitID[?]", n)
      n = tonumber(ship ~= 0 and c.GetControllableSubordinateFleetUnits(buf, n, ship, -1)
        or c.GetFleetUnitSubordinateFleetUnits(buf, n, unit, -1)) or 0
      for j = 0, n - 1 do out[#out + 1] = tonumber(buf[j]) end
    end
    return out
  end,
  info = function(fu)
    local i = ffi.C.GetFleetUnitInfo(fu)
    return i.macro ~= nil and ffi.string(i.macro) or "", i.idcode ~= nil and ffi.string(i.idcode) or ""
  end,
}
local function fwdFleetObj(fu)
  fu = tonumber(fu) or 0
  if fu == 0 then return { z = 1 } end
  local ship, steps = X.fwdFleetPath(fu, fwdFleetApi)
  if not ship then return { lost = 1 } end
  local o = fwdObj(ship)
  if not o.k then return { lost = 1 } end
  return { L = o.k, c = o.c, m = o.m, path = steps }
end

local function fwdValue(k, v)
  if k == "b" then return v == true or v == 1
  elseif k == "s" then return tostring(v or "")
  elseif k == "p" then
    local n = {}
    for num in tostring(v or ""):gmatch("[^,]+") do n[#n + 1] = tonumber(num) or 0 end
    return ffi.new("UIPosRot", { x = n[1] or 0, y = n[2] or 0, z = n[3] or 0, yaw = n[4] or 0, pitch = n[5] or 0, roll = n[6] or 0 })
  elseif k == "w" then
    local list = X.fwdWsysParse(v)
    if not list then return nil end
    local arr, n, keep = X.fwdWsysArray(list)
    return arr, keep, n
  end
  return tonumber(v) or 0
end

local function fwdLocal(e)
  local kinds = fwdKindsOf(e.fn)
  if not kinds then return false end
  local args, keep, len = {}, {}, {}
  for i = 1, #kinds do
    local k = kinds:sub(i, i)
    if k == "u" or k == "F" then args[i] = tonumber(e[i]) or 0
    else
      local val, kp, n = fwdValue(k, e[i])
      if val == nil then return false end
      args[i], keep[i] = val, kp
      if k == "w" then len[i + 1] = n end
    end
  end
  for i, n in pairs(len) do args[i] = n end
  X.fwdKeep = keep
  B.fwdPass(true)
  local ok, r = pcall(function() return ffi.C[e.fn](unpack(args, 1, #kinds)) end)
  B.fwdPass(false)
  X.fwdKeep = nil
  if not ok then log("fwd " .. tostring(e.fn) .. " here: " .. tostring(r)) end
  return ok
end

local sectorIds
local function sectorTable(known)
  local t = {}
  local okc, cls = pcall(GetClusters, known)
  for _, cl in ipairs(okc and cls or {}) do
    for _, s in ipairs(GetSectors(cl) or {}) do
      local ok, m = pcall(GetComponentData, s, "macro")
      if ok and m then t[tostring(m)] = ConvertIDTo64Bit(s) end
    end
  end
  return t
end
function X.sectorOfMacro(mac)
  mac = tostring(mac or "")
  if not sectorIds then sectorIds = sectorTable(true) end
  if not sectorIds[mac] and mac ~= "" then
    for m, s in pairs(sectorTable(false)) do sectorIds[m] = s end
  end
  return sectorIds[mac] or 0
end

X.fwdStart = math.floor(now() * 1000)
X.fwdIdN = 0
local function fwdNewId()
  X.fwdIdN = X.fwdIdN + 1
  return string.format("%d.%d.%d", tonumber(X.session.slot) or 0, X.fwdStart, X.fwdIdN)
end
X.fwdOut, X.fwdOutN = {}, 0
X.fwdDone, X.fwdDoneList = {}, {}
X.fwdWaiting = {}
X.fwdLocalQueue = {}
X.fwdHoldQueue = {}
local function fwdMarkDone(id)
  if X.fwdDone[id] then return end
  X.fwdDone[id] = true
  local l = X.fwdDoneList
  l[#l + 1] = id
  if #l > FWD_DONE_MAX then X.fwdDone[table.remove(l, 1)] = nil end
end
function X.fwdAnswered(id)
  id = id and tostring(id)
  if id and X.fwdOut[id] then
    X.fwdOut[id] = nil
    X.fwdOutN = X.fwdOutN - 1
    X.fwdStats.answered = X.fwdStats.answered + 1
  end
end
local function fwdAnswer(id, to)
  if tonumber(to) == tonumber(X.session.slot) then X.fwdAnswered(id)
  else X.netSendRecord(to, "fwda", { id = id }) end
end
function X.fwdSendCall(rec)
  X.netSendRecord("all", "fwd", rec)
  if X.fwdOut[rec.id] then return end
  if X.fwdOutN >= FWD_OUT_MAX then
    local oldId, oldAt
    for id, o in pairs(X.fwdOut) do
      if not oldAt or o.first < oldAt then oldId, oldAt = id, o.first end
    end
    if oldId then
      X.fwdOut[oldId] = nil
      X.fwdOutN = X.fwdOutN - 1
      X.fwdStats.unanswered = X.fwdStats.unanswered + 1
    end
  end
  local t = now()
  X.fwdOut[rec.id] = { rec = rec, at = t, first = t, tries = 0 }
  X.fwdOutN = X.fwdOutN + 1
end
local function fwdResend(t)
  for id, o in pairs(X.fwdOut) do
    if t - o.at >= FWD_ANSWER_S then
      if o.tries >= FWD_TRIES then
        X.fwdOut[id] = nil
        X.fwdOutN = X.fwdOutN - 1
        X.fwdStats.unanswered = X.fwdStats.unanswered + 1
        log("fwd " .. tostring(o.rec.fn) .. " " .. id .. ": no game made it, given up")
      else
        o.tries, o.at = o.tries + 1, t
        X.netSendRecord("all", "fwd", o.rec)
        X.fwdLocalQueue[#X.fwdLocalQueue + 1] = { v = o.rec, from = X.session.slot }
        X.fwdStats.replayed = X.fwdStats.replayed + 1
      end
    end
  end
end

X.FWD_JOURNAL = {
  SetFleetManagement = { "fm" },
  SetSubordinateGroupProtectedLocation = { "pp", 2 },
  SetAllowedWeaponSystems = { "ws", 2 },
  SetOrderSyncPointID = { "sp", 2 },
  RemoveOrderSyncPointID = { "sp", 2 },
  SetSyncPointAutoReleaseFromOrder = { "spr", 2 },
  RemoveFleetUnit = { "fux", 1 },
  SetFleetUnitSubordinateGroupAssignment = { "fua", 1, 2 },
  AddFleetUnitSubordinate = { "fus", 1, 2, 3 },
  SetFleetUnitCommander = { "fuc", 1 },
  ReassignControllableToFleetUnit = { "fur" },
}
local fwdCopiesOf = {}
local function fwdForCopies(fn)
  fn = tostring(fn or "")
  if fwdCopiesOf[fn] == nil then
    local yes = X.FWD_JOURNAL[fn] ~= nil
    local _, names = fwdKindsOf(fn)
    if yes and not names then yes = nil end
    for _, pn in ipairs(names or {}) do
      if FWD_ORDER_IDX[pn] or pn == "syncid" then yes = false end
    end
    if yes == nil then return false end
    fwdCopiesOf[fn] = yes
  end
  return fwdCopiesOf[fn]
end
X.fwdForCopies = fwdForCopies
X.fwdCopyDone, X.fwdCopyDoneList = {}, {}
local FWD_JOURNAL_PER_OBJECT = 32
X.fwdJournal = {}
X.fwdJournalDirty = {}
local function fwdArgText(x)
  if type(x) ~= "table" then return tostring(x) end
  if x.v ~= nil then return tostring(x.v) end
  if x.z then return "0" end
  local s = tostring(x.k or x.w or x.L or x.r or x.sec or "")
  if x.t then s = s .. "/" .. tostring(x.t) end
  if x.n then s = s .. "/" .. tostring(x.n) end
  for _, st in ipairs(x.path or {}) do
    s = s .. "/" .. tostring(st.g) .. ":" .. tostring(st.m) .. ":" .. tostring(st.c) .. ":" .. tostring(st.o)
  end
  return s
end
function X.fwdJournalSlot(rec)
  local spec = type(rec) == "table" and X.FWD_JOURNAL[tostring(rec.fn or "")]
  if not spec then return nil end
  local a, key = rec.a or {}, nil
  for _, x in ipairs(a) do
    if type(x) == "table" and (x.k or x.w or x.L or x.r) then key = tostring(x.k or x.w or x.L or x.r); break end
  end
  if not key or key == "" then return nil end
  local s = spec[1]
  for j = 2, #spec do s = s .. "|" .. fwdArgText(a[spec[j]]) end
  return key, s
end
function X.fwdJournalPut(rec, quiet)
  local key, slot = X.fwdJournalSlot(rec)
  if not key or not rec.id then return false end
  local j = X.fwdJournal[key]
  if not j then
    j = { n = 0, q = 0, e = {} }
    X.fwdJournal[key] = j
  end
  if not j.e[slot] then
    if j.n >= FWD_JOURNAL_PER_OBJECT then return false end
    j.n = j.n + 1
  end
  j.q = j.q + 1
  j.e[slot] = { fn = rec.fn, kinds = rec.kinds, a = rec.a, od = rec.od, id = tostring(rec.id), j = 1, q = j.q }
  if not quiet then X.fwdJournalDirty[key] = true end
  X.fwdStats.journaled = X.fwdStats.journaled + 1
  return true
end
function X.fwdJournalOf(key)
  local j, list = X.fwdJournal[tostring(key or "")], {}
  if not j then return list end
  for _, r in pairs(j.e) do list[#list + 1] = r end
  table.sort(list, function(a, b) return a.q < b.q end)
  return list
end
function X.rekeyJournal(comp, key)
  local okc, code, macro = pcall(GetComponentData, ConvertStringToLuaID(compText(comp)), "idcode", "macro")
  if not okc or code == nil or macro == nil then return end
  local old = tostring(code) .. "|" .. tostring(macro)
  local j = X.fwdJournal[old]
  if old == key or not j or X.fwdJournal[key] then return end
  for _, r in pairs(j.e) do
    for _, x in ipairs(r.a or {}) do
      if type(x) == "table" then
        if x.k == old then x.k = key end
        if x.w == old then x.w = key end
        if x.r == old then x.r = key end
      end
    end
  end
  X.fwdJournal[key], X.fwdJournal[old] = j, nil
  X.fwdJournalDirty[key], X.fwdJournalDirty[old] = true, true
  if X.fwdForCopies and X.netSendRecord and X.session and X.session.role then
    for _, r in pairs(j.e) do
      if X.fwdForCopies(r.fn) and r.id then
        local rec = { fn = r.fn, kinds = r.kinds, a = r.a, seq = r.seq, od = r.od, id = r.id, cp = 1 }
        pcall(X.netSendRecord, "all", "fwd", rec)
        X.fwdStats.rekeySent = (X.fwdStats.rekeySent or 0) + 1
      end
    end
  end
end
local function fwdJournalFlush()
  local dirty = X.fwdJournalDirty
  X.fwdJournalDirty = {}
  for key in pairs(dirty) do
    local list = {}
    for _, r in ipairs(X.fwdJournalOf(key)) do
      list[#list + 1] = { fn = r.fn, kinds = r.kinds, a = r.a, od = r.od, id = r.id, j = 1 }
    end
    AddUITriggeredEvent("X4Online_Fwd", "Journal", X.wire.toMD({ k = key, e = X.wire.array(list) }, X.mdKeyPrefix))
  end
end
local function fwdOwnedByPlayer(id)
  local ok, owner = pcall(GetComponentData, ConvertStringToLuaID(tostring(id)), "owner")
  return ok and owner == "player"
end

local FWD_PENDING = 1000
local FWD_RETRY_S, FWD_RETRY_FOR = 3, 90
X.fwdRetry = {}
X.fwdPending = {}
X.fwdNext = 0
local function fwdIn(v, from)
  X.fwdStats.inn = X.fwdStats.inn + 1
  if type(v) ~= "table" or not fwdKindsOf(tostring(v.fn or "")) then X.fwdStats.failed = X.fwdStats.failed + 1; return end
  local id = v.id and tostring(v.id) or nil
  if id and X.fwdDone[id] then
    X.fwdStats.dup = X.fwdStats.dup + 1
    fwdAnswer(id, from)
    return
  end
  if id and X.fwdWaiting[id] then X.fwdStats.dup = X.fwdStats.dup + 1; return end
  X.fwdNext = X.fwdNext + 1
  X.fwdPending[X.fwdNext] = { v = v, from = from }
  local old = X.fwdPending[X.fwdNext - FWD_PENDING]
  if old then
    if old.v.id then X.fwdWaiting[tostring(old.v.id)] = nil end
    X.fwdPending[X.fwdNext - FWD_PENDING] = nil
  end
  if id then X.fwdWaiting[id] = X.fwdNext end
  local objs = {}
  for i, x in ipairs(v.a or {}) do
    local key = type(x) == "table" and (x.k or x.w or x.L or x.r) or nil
    if key then objs[#objs + 1] = { i = i, k = key, c = x.c or "", m = x.m or "" } end
  end
  local t = { n = X.fwdNext, fn = tostring(v.fn or ""), from = from, count = #objs,
    cp = (tonumber(v.cp) == 1 and fwdForCopies(v.fn)) and 1 or 0 }
  for j, o in ipairs(objs) do
    t["i" .. j], t["k" .. j], t["c" .. j], t["m" .. j] = o.i, o.k, o.c, o.m
  end
  local ns = 0
  for i, x in ipairs(v.a or {}) do
    if type(x) == "table" and x.sec and x.sec ~= "" then
      ns = ns + 1
      t["si" .. ns], t["sm" .. ns] = i, tostring(x.sec)
    end
  end
  t.scount = ns
  AddUITriggeredEvent("X4Online_Fwd", "In", t)
end
X.fwdIn = fwdIn
X.onNet("fwd", fwdIn)
X.onNet("fwda", function(v) if type(v) == "table" then X.fwdAnswered(v.id) end end)

local FWD_FALLBACK = { TakeShipFromInternalStorage = true }
local function fwdIdText(x)
  local n = tonumber(x)
  return n and string.format("%.0f", n) or tostring(x)
end
local function fwdRefused(fn, ship, args, n, swap)
  local a = {}
  for i = 1, n do a[i] = fwdIdText(args[i]) end
  local owner, cont, contOwner = "?", 0, "?"
  if ship then
    pcall(function()
      owner = tostring(GetComponentData(ConvertStringToLuaID(fwdIdText(ship)), "owner"))
      cont = tonumber(ffi.C.GetContextByClass(ship, "container", false)) or 0
      if cont ~= 0 then contOwner = tostring(GetComponentData(ConvertStringToLuaID(fwdIdText(cont)), "owner")) end
    end)
  end
  log(string.format("fwd %s refused here: args (%s), object %s owner %s, in %s owner %s, owner swap %s%s",
    tostring(fn), table.concat(a, ", "), fwdIdText(ship), owner, fwdIdText(cont), contOwner, tostring(swap),
    FWD_FALLBACK[fn] and "; handed to MD" or ""))
  X.fwdStats.refused = (X.fwdStats.refused or 0) + 1
  if FWD_FALLBACK[fn] and ship then
    pcall(AddUITriggeredEvent, "X4Online_Fwd", "Fallback", { fn = fn, obj = ConvertStringToLuaID(fwdIdText(ship)) })
  end
end

local function fwdDo(q)
  if type(q) ~= "table" then return end
  local n = tonumber(q["$n"] or q.n)
  local pend = n and X.fwdPending[n]
  X.fwdPending[n or -1] = nil
  if pend and pend.v.id then X.fwdWaiting[tostring(pend.v.id)] = nil end
  if pend and (q["$ok"] or q.ok) ~= 1 and tonumber(pend.v.cp) == 1 then
    local id = pend.v.id and tostring(pend.v.id)
    local r = id and X.fwdRetry[id]
    local t = now()
    if id and not X.fwdCopyDone[id] and not (r and t - r.first > FWD_RETRY_FOR) then
      X.fwdRetry[id] = { v = pend.v, from = pend.from, first = r and r.first or t, at = t + FWD_RETRY_S }
    elseif id and r then
      X.fwdRetry[id] = nil
      X.fwdStats.retryGaveUp = (X.fwdStats.retryGaveUp or 0) + 1
    end
  end
  if not pend or (q["$ok"] or q.ok) ~= 1 or not fwdDeclare() then return end
  local v = pend.v
  if v.id then X.fwdRetry[tostring(v.id)] = nil end
  local onCopy = (q["$copy"] or q.copy) == 1
  if onCopy then
    local id = v.id and tostring(v.id)
    if not id or X.fwdCopyDone[id] then return end
    X.fwdCopyDone[id] = true
    local l = X.fwdCopyDoneList
    l[#l + 1] = id
    if #l > FWD_DONE_MAX then X.fwdCopyDone[table.remove(l, 1)] = nil end
    X.fwdStats.onCopy = (X.fwdStats.onCopy or 0) + 1
  elseif v.id then
    fwdMarkDone(tostring(v.id))
    fwdAnswer(tostring(v.id), pend.from)
  end
  local fn = tostring(v.fn or "")
  local kinds, names = fwdKindsOf(fn)
  if not kinds then X.fwdStats.failed = X.fwdStats.failed + 1; return end
  local args, keep, len = {}, {}, {}
  local res = {}
  for _, p in ipairs(q["$o"] or q.o or {}) do res[tonumber(p[1])] = ConvertStringTo64Bit(tostring(p[2])) end
  local ship
  for i = 1, #kinds do
    local k = kinds:sub(i, i)
    if (k == "u" or k == "F") and res[i] then ship = res[i]; break end
  end
  local function drop(i, why)
    X.fwdStats.failed = X.fwdStats.failed + 1
    log(string.format("fwd %s not made: argument %d %s", fn, i, why))
  end
  for i = 1, #kinds do
    local k, x = kinds:sub(i, i), (v.a or {})[i] or {}
    if k == "u" then
      if x.z then args[i] = 0
      elseif x.w then
        args[i] = res[i] and ffi.C.GetUpgradeSlotCurrentComponent(res[i], x.t, x.n) or 0
      elseif x.r then
        args[i] = res[i] and fwdResearchModules(res[i])[tonumber(x.n) or 0] or 0
      elseif x.sec then args[i] = res[i] or X.sectorOfMacro(x.sec)
      else args[i] = res[i] or 0 end
      if args[i] == 0 and not x.z then return drop(i, "not found here (" .. fwdArgText(x) .. ")") end
    elseif k == "F" then
      if x.z then args[i] = 0
      elseif res[i] and x.path then args[i] = X.fwdFleetFind(tonumber(res[i]) or 0, x.path, fwdFleetApi)
      else args[i] = 0 end
      if args[i] == 0 and not x.z then return drop(i, "fleet unit not found here (" .. fwdArgText(x) .. ")") end
    elseif k == "n" and (names or {})[i] == "syncid" then
      args[i] = X.fwdSyncLocal(pend.from, x.v, fwdSyncInUse)
      if args[i] == 0 and (tonumber(x.v) or 0) > 0 then return drop(i, "no free sync point for " .. tostring(x.v)) end
    else
      local val, kp, cnt = fwdValue(k, x.v)
      if val == nil then return drop(i, "unreadable (" .. tostring(x.v) .. ")") end
      local od = v.j and type(v.od) == "table" and v.od["o" .. i]
      if od and ship and (tonumber(x.v) or 0) > 0 and fwdOrderDefAt(ship, x.v) ~= od then
        X.fwdStats.stale = X.fwdStats.stale + 1
        log(string.format("fwd %s not made: order %s here is %s, not %s", fn, tostring(x.v), tostring(fwdOrderDefAt(ship, x.v)), tostring(od)))
        return
      end
      args[i], keep[i] = val, kp
      if k == "w" then len[i + 1] = cnt end
    end
  end
  for i, cnt in pairs(len) do args[i] = cnt end
  local call = function() return ffi.C[fn](unpack(args, 1, #kinds)) end
  X.fwdKeep = keep
  B.fwdPass(true)
  local okc, r
  local swap = "none"
  if ship and X.ownerReady() then
    swap = "swapped"
    okc, r = X.asOwner(ship, "container", call)
    if not okc and tostring(r):find("not swapped", 1, true) then swap = "refused: " .. tostring(r); okc, r = pcall(call) end
  else
    swap = ship and ("not ready: " .. tostring(select(2, X.ownerReady()))) or "no ship"
    okc, r = pcall(call)
  end
  B.fwdPass(false)
  X.fwdKeep = nil
  X.fwdStats.lastResult = tostring(r)
  if okc then
    X.fwdStats.done = X.fwdStats.done + 1
    X.fwdJournalPut(v)
  else X.fwdStats.failed = X.fwdStats.failed + 1; log("fwd " .. tostring(v.fn) .. ": " .. tostring(r)) end
  local shown = {}
  for i = 1, #kinds do shown[i] = tostring(args[i]) end
  log(string.format("fwd %s made%s: %s %s (owner swap %s; arguments %s)", tostring(v.fn), onCopy and " on the copy" or "", tostring(okc), tostring(r), swap, table.concat(shown, ", ")))
  if okc and r == false and not onCopy then fwdRefused(fn, ship, args, #kinds, swap) end
end
RegisterEvent("X4Online.FwdDo", function()
  for _, q in ipairs(X.drain("$x4o_fwddo")) do fwdDo(q) end
end)

X.onFrame(function()
  if not (B and B.fwdTake) then return end
  local t = now()
  if X.fwdOutN > 0 and t >= (X.fwdNextCheck or 0) then
    X.fwdNextCheck = t + 0.5
    fwdResend(t)
  end
  if #X.fwdLocalQueue > 0 then
    local lq = X.fwdLocalQueue
    X.fwdLocalQueue = {}
    for _, e in ipairs(lq) do fwdIn(e.v, e.from) end
  end
  if next(X.fwdRetry) and t >= (X.fwdRetryCheck or 0) then
    X.fwdRetryCheck = t + 1
    for id, r in pairs(X.fwdRetry) do
      if t >= r.at then
        r.at = t + FWD_RETRY_S
        X.fwdStats.retried = (X.fwdStats.retried or 0) + 1
        fwdIn(r.v, r.from)
      end
    end
  end
  if #X.fwdHoldQueue > 0 then
    local hq = X.fwdHoldQueue
    X.fwdHoldQueue = {}
    for _, key in ipairs(hq) do
      for _, r in ipairs(X.fwdJournalOf(key)) do
        X.fwdSendCall({ fn = r.fn, kinds = r.kinds, a = r.a, od = r.od, id = r.id, j = 1 })
        X.fwdStats.journalSent = X.fwdStats.journalSent + 1
      end
    end
  end
  if next(X.fwdJournalDirty) then fwdJournalFlush() end
  local list, dropped = B.fwdTake()
  X.fwdStats.dropped = X.fwdStats.dropped + (dropped or 0)
  if type(list) ~= "table" or #list == 0 then return end
  if not fwdDeclare() then return end
  local inSession = X.session.role == "host" or X.session.role == "joiner"
  for _, e in ipairs(list) do
    local _, names = fwdKindsOf(e.fn)
    names = names or {}
    local a, ok, ship, act, od = {}, true, nil, nil, nil
    for i = 1, #e.kinds do
      local k = e.kinds:sub(i, i)
      if k == "u" then ship = tonumber(e[i]); break end
    end
    for i = 1, #e.kinds do
      local k, v = e.kinds:sub(i, i), e[i]
      if k == "u" then
        a[i] = fwdObj(v)
        act = act or tonumber(v)
      elseif k == "F" then
        a[i] = fwdFleetObj(v)
        if a[i].lost then ok = false end
        act = act or (X.fwdFleetPath(tonumber(v) or 0, fwdFleetApi))
      elseif k == "w" then
        a[i] = { v = v }
        if tostring(v):sub(1, 1) == "!" then ok = false end
      elseif FWD_ORDER_IDX[names[i] or ""] and ship then
        local ti = fwdOrderIdxOn(ship, v)
        if ti == nil then ok = false end
        a[i] = { v = ti }
        if (tonumber(v) or 0) > 0 then
          od = od or {}
          od["o" .. i] = fwdOrderDefAt(ship, v)
        end
      else a[i] = { v = v } end
    end
    local rec = { fn = e.fn, kinds = e.kinds, a = a, seq = e.seq, od = od }
    if e.journal then
      if ok and inSession and act and fwdOwnedByPlayer(act) then
        rec.id = fwdNewId()
        X.fwdJournalPut(rec)
        if fwdForCopies(e.fn) then
          rec.cp = 1
          X.netSendRecord("all", "fwd", rec)
          X.fwdStats.toCopies = (X.fwdStats.toCopies or 0) + 1
        end
      end
    else
      if e.mode == "d" then fwdLocal(e) end
      if ok then
        rec.id = fwdNewId()
        if fwdForCopies(e.fn) and e.mode ~= "d" then
          rec.cp = 1
          X.fwdLocalQueue[#X.fwdLocalQueue + 1] = { v = rec, from = X.session.slot }
        end
        X.fwdSendCall(rec)
        X.fwdJournalPut(rec)
        X.fwdStats.out = X.fwdStats.out + 1
        X.fwdStats.last = e.fn
      else
        X.fwdStats.failed = X.fwdStats.failed + 1
        log("fwd " .. tostring(e.fn) .. ": not sent (an argument has no place in the running game)")
      end
    end
  end
end)

RegisterEvent("X4Online.FwdHold", function()
  if not (B and B.fwdHold) then return end
  local declared = fwdDeclare()
  for _, e in ipairs(X.drain("$x4o_fwdhold")) do
    local s = e["$s"] or e.s
    if s then
      local id = tonumber(ConvertStringTo64Bit(tostring(s))) or 0
      local on = (e["$on"] or e.on) == 1
      B.fwdHold(id, on)
      if declared and id ~= 0 and ffi.C.IsComponentClass(id, "station") then
        for _, m in ipairs(fwdResearchModules(id)) do B.fwdHold(m, on) end
      end
      if on and id ~= 0 then
        local key = X.keyOf(id)
        if X.fwdJournal[key] then X.fwdHoldQueue[#X.fwdHoldQueue + 1] = key end
      end
    end
  end
end)
RegisterEvent("X4Online.FwdClear", function()
  if B and B.fwdClear then B.fwdClear() end
  X.fwdSync = { map = {}, used = {} }
end)
RegisterEvent("X4Online.FwdJournal", function()
  for _, e in ipairs(X.drain("$x4o_fwdj")) do
    local t = X.numbersOf(X.wire.fromMD(e))
    if type(t) == "table" then
      for _, r in ipairs(t.e or {}) do X.fwdJournalPut(r, true) end
    end
  end
end)
RegisterEvent("X4Online.FwdReplay", function()
  for _, e in ipairs(X.drain("$x4o_fwdrp")) do
    local t = X.numbersOf(X.wire.fromMD(e))
    if type(t) == "table" then
      for _, r in ipairs(t.e or {}) do
        X.fwdJournalPut(r, true)
        X.fwdLocalQueue[#X.fwdLocalQueue + 1] = { v = r, from = tonumber(t.from) or X.session.slot }
      end
    end
  end
end)

local function init()
  log(string.format("start: package=%s loadlib=%s cpath=%s ffi.load=%s GetExtensionList=%s getElapsedTime=%s",
    type(package), type(package) == "table" and type(package.loadlib) or "-",
    type(package) == "table" and tostring(package.cpath) or "-", type(ffi.load), type(GetExtensionList),
    type(getElapsedTime)))
  B = loadPipe()
  if B and B.frameGate then
    local okg, g = pcall(B.frameGate)
    X.gateClosed = okg and g == 0
  end
  if B then
    for s = 0, SLOTS - 1 do
      pcall(B.close, s)
    end
    log("pipe module loaded via " .. B.via .. " (" .. tostring(B.path) .. "), version " .. tostring(B.version))
    local ready, why = X.ownerReady()
    log("owner swap: " .. (ready and "" or "off: ") .. tostring(why))
    local iready, iwhy = X.illegalReady()
    log("faction illegal wares: " .. (iready and "" or "off: ") .. tostring(iwhy))
    if B.ordersHook then
      local okh, hooked, of, text = pcall(B.ordersHook, SetOrderParam, RemoveOrderListParam)
      log(string.format("order watch: %s of %s hooked %s", tostring(okh and hooked), tostring(of), tostring(okh and text or hooked)))
      if B.ordersWatch then pcall(B.ordersWatch, true) end
    end
    if B.fwdInstall then
      local okf, hooked, of = pcall(B.fwdInstall)
      if B.fwdOn then pcall(B.fwdOn, 1) end
      local _, _, _, _, _, _, ftext = pcall(B.fwdStatus)
      log(string.format("forwarded calls: %s of %s hooked (%s)", tostring(okf and hooked), tostring(of), tostring(ftext)))
    end
    if B.listsInstall then
      local okl, hooked, of = pcall(B.listsInstall)
      if B.listsClear then pcall(B.listsClear) end
      log(string.format("list menus: %s of %s hooked", tostring(okl and hooked), tostring(of)))
    end
    if B.ordshowInstall then
      local oko, hooked, of = pcall(B.ordshowInstall)
      if B.ordshowClear then pcall(B.ordshowClear) end
      log(string.format("puppet orders: %s of %s hooked", tostring(oko and hooked), tostring(of)))
    end
    if B.nodmgSet and B.nodmgStatus then
      pcall(B.nodmgSet, 0, 0)
      if B.nodmgClear then pcall(B.nodmgClear) end
      local okn, st, _, _, _, _, _, why = pcall(B.nodmgStatus)
      X.noDamage = okn and st == 1
      log(string.format("no damage from puppets: %s (%s)", X.noDamage and "on" or "off", tostring(okn and why or st)))
    end
    if B.beat then
      pcall(B.beat)
      log("dumps: " .. tostring(B.dumpDir and B.dumpDir() or "?") .. (B.replaying and B.replaying() and " (replaying recorded traffic)" or ""))
    end
    local ok, cl = pcall(function() return B.cmdline and B.cmdline() or "" end)
    X.commandLine = ok and cl or ""
    local p = X.commandLine:match("%-x4online_pipe%s+\"?([%w_%.%-]+)")
    if p then
      X.pipe = p
    end
    log("pipe name " .. X.pipe .. (p and " (from the command line)" or " (default)"))
    X.defaultPipe = X.pipe
    X.connect()
  else
    log("no pipe module: " .. table.concat(tried, " | "))
    if type(package) ~= "table" then
      log("Protected UI Mode is on: turn it off in the game's settings and restart X4, or X4 Online can't connect")
      X.protectedUI = true
    end
  end
  SetScript("onUpdate", onUpdate)
  local n = autoload()
  log("ready, " .. n .. " autoload(s)")
  toMD("Ready", status())
end

init()
