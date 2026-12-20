--[[
  autorun/evodrv.lua - BlackCat bridge to the Veil kernel driver
  ============================================================================
  Loaded automatically by BlackCat at startup.  The heavy lifting lives in
  plugins\evodrv.dll (raw globals evoDrv*); this script exposes the friendly
  evodrv.* namespace (and an identical veil.* alias).

  Real driver: Veil (driver_base 2.2.0), IOCTL family 0x00222xxx over the
  per-load device \\.\VeilDev_XXXXXXXX (read from
  HKLM\SYSTEM\CurrentControlSet\Services\Veil\Parameters\DeviceLink).
  The plugin does NOT install the driver: load Veil first (GUI / loader /
  `sc start Veil`), then start BlackCat as Administrator.

  Safety: if the plugin is missing, evodrv.available == false and every
  function returns false/"reason" without dialogs.  If the driver is not
  loaded, connect()/attach() return false/"reason" and other calls degrade to
  nil, "reason".  Nothing throws.

  Attach model: token == target pid.  evodrv.token / evodrv.pid remember the
  most recent successful attach() so functions can be called without a token.
  ============================================================================
]]

evodrv = evodrv or {}

local M = evodrv
local PLUGIN_MISSING = "evodrv plugin is not loaded"

M.available = (type(evoDrvConnect) == "function")
M.connected = false
M.token = nil
M.pid = nil
M.defaultMode = 1   -- Veil memory mode 1..6 (1 = virtual, default)

-- Forward declarations for raw globals after the plugin has been loaded.
local raw_connect      = evoDrvConnect
local raw_disconnect   = evoDrvDisconnect
local raw_isconnected  = evoDrvIsConnected
local raw_getversion   = evoDrvGetVersion
local raw_openprocess  = evoDrvOpenProcess
local raw_closeprocess = evoDrvCloseProcess
local raw_queryprocess = evoDrvQueryProcess
local raw_processinfo  = evoDrvProcessInfo
local raw_readmemory   = evoDrvReadMemory
local raw_writememory  = evoDrvWriteMemory
local raw_queryregion  = evoDrvQueryRegion
local raw_queryregions = evoDrvQueryRegions
local raw_getmodule    = evoDrvGetModule
local raw_modulelist   = evoDrvModuleList
local raw_moduleinfo   = evoDrvModuleInfo
local raw_sysmodules   = evoDrvSystemModules
local raw_enumthreads  = evoDrvEnumThreads
local raw_suspend      = evoDrvSuspendThread
local raw_resume       = evoDrvResumeThread
local raw_getcontext   = evoDrvGetContext
local raw_setcontext   = evoDrvSetContext
local raw_injectpath   = evoDrvInjectPath
local raw_injectbuffer = evoDrvInjectBuffer
local raw_memprotect   = evoDrvMemProtect
local raw_memalloc     = evoDrvMemAlloc
local raw_memfree      = evoDrvMemFree
local raw_mdlalloc     = evoDrvMdlAlloc
local raw_mdlfree      = evoDrvMdlFree
local raw_handlelist   = evoDrvHandleList
local raw_handledup    = evoDrvHandleDuplicate
local raw_readphysical = evoDrvReadPhysical
local raw_protect      = evoDrvProtect
local raw_unprotect    = evoDrvUnprotect
local raw_ioctl        = evoDrvIoctl

local function fail_unavailable()
  return false, PLUGIN_MISSING
end

-- Convert a Lua string or byte table to a Lua string.
local function to_bytes(data)
  if type(data) == "string" then
    return data
  end
  if type(data) ~= "table" then
    return nil, "data must be a string or a table of bytes"
  end
  local out = {}
  for i = 1, #data do
    local b = tonumber(data[i]) or 0
    out[i] = string.char(b % 256)
  end
  return table.concat(out)
end

local function ensure_connected()
  if not M.available then
    return false, PLUGIN_MISSING
  end
  if M.connected and raw_isconnected and raw_isconnected() then
    return true
  end
  return M.connect()
end

local function pick_token(token)
  if token ~= nil then
    return token
  end
  return M.token
end

local function pick_pid(pid)
  if pid ~= nil then
    return pid
  end
  if M.pid ~= nil then
    return M.pid
  end
  if type(getOpenedProcessID) == "function" then
    return getOpenedProcessID()
  end
  return nil
end

if not M.available then
  -- Plugin DLL was not found / failed to load: keep the whole API callable.
  M.connect          = fail_unavailable
  M.disconnect       = fail_unavailable
  M.isconnected      = function() return false end
  M.version          = fail_unavailable
  M.attach           = fail_unavailable
  M.detach           = fail_unavailable
  M.status           = function() return { available = false, connected = false, pid = nil, token = nil } end
  M.processInfo      = fail_unavailable
  M.processQuery     = fail_unavailable
  M.readBytes        = fail_unavailable
  M.writeBytes       = fail_unavailable
  M.readByte         = fail_unavailable
  M.readWord         = fail_unavailable
  M.readInteger      = fail_unavailable
  M.readQword        = fail_unavailable
  M.readFloat        = fail_unavailable
  M.readDouble       = fail_unavailable
  M.writeByte        = fail_unavailable
  M.writeWord        = fail_unavailable
  M.writeInteger     = fail_unavailable
  M.writeQword       = fail_unavailable
  M.writeFloat       = fail_unavailable
  M.writeDouble      = fail_unavailable
  M.queryRegion      = fail_unavailable
  M.queryRegions     = fail_unavailable
  M.memAlloc         = fail_unavailable
  M.memFree          = fail_unavailable
  M.memProtect       = fail_unavailable
  M.mdlAlloc         = fail_unavailable
  M.mdlFree          = fail_unavailable
  M.getModule        = fail_unavailable
  M.enumModules      = fail_unavailable
  M.moduleList       = fail_unavailable
  M.moduleInfo       = fail_unavailable
  M.systemModules    = fail_unavailable
  M.enumerateThreads = fail_unavailable
  M.suspendThread    = fail_unavailable
  M.resumeThread     = fail_unavailable
  M.getContext       = fail_unavailable
  M.setContext       = fail_unavailable
  M.modifyContext    = fail_unavailable
  M.injectPath       = fail_unavailable
  M.injectBuffer     = fail_unavailable
  M.handleList       = fail_unavailable
  M.handleDuplicate  = fail_unavailable
  M.readPhysical     = fail_unavailable
  M.protect          = fail_unavailable
  M.unprotect        = fail_unavailable
  M.ioctl            = fail_unavailable
  veil = M
  return
end

-- ---------------------------------------------------------------------------
-- Connection / lifetime
-- ---------------------------------------------------------------------------
function M.connect(deviceName)
  local ok, err = raw_connect(deviceName)
  if not ok then
    M.connected = false
    return false, err
  end
  M.connected = true
  return true
end

function M.disconnect()
  if raw_disconnect then
    raw_disconnect()
  end
  M.connected = false
  M.token = nil
  M.pid = nil
  return true
end

function M.isconnected()
  if raw_isconnected then
    M.connected = raw_isconnected() and true or false
  else
    M.connected = false
  end
  return M.connected
end

function M.version()
  return raw_getversion()
end

function M.attach(pid, access)
  if not M.available then
    return false, PLUGIN_MISSING
  end
  local ok, err = ensure_connected()
  if not ok then
    return false, err
  end
  if M.token ~= nil then
    pcall(M.detach)
  end
  pid = pick_pid(pid)
  if not pid or pid == 0 then
    return false, "no target pid (open a process in BlackCat first or pass a pid)"
  end
  local token, oerr = raw_openprocess(pid, access or 3)
  if not token then
    return false, oerr
  end
  M.token = token
  M.pid = pid
  return token
end

function M.detach()
  if not M.available then
    return false, PLUGIN_MISSING
  end
  if M.token ~= nil then
    local ok, err = raw_closeprocess(M.token)
    M.token = nil
    M.pid = nil
    if not ok then
      return false, err
    end
  end
  return true
end

function M.status()
  local st = {
    available = M.available,
    connected = M.isconnected(),
    pid = M.pid,
    token = M.token,
  }
  if st.connected then
    local v, err = raw_getversion()
    if type(v) == "table" then
      st.device = v.device
      st.protocol = v.protocol
      st.channel = v.channel
    elseif err then
      st.error = err
    end
  end
  return st
end

-- ---------------------------------------------------------------------------
-- Process information
-- ---------------------------------------------------------------------------
function M.processInfo(pid)
  return raw_processinfo(pick_pid(pid))
end

function M.processQuery(token)
  token = pick_token(token)
  if token == nil then
    return nil, "not attached"
  end
  return raw_queryprocess(token)
end

-- ---------------------------------------------------------------------------
-- Memory read / write (chunked to <= 4 MiB inside the plugin; mode 1..6)
-- ---------------------------------------------------------------------------
function M.readBytes(address, size, token, mode)
  token = pick_token(token)
  if token == nil then
    return nil, "not attached"
  end
  return raw_readmemory(token, address, size, mode or M.defaultMode or 1)
end

function M.writeBytes(address, data, token, mode)
  token = pick_token(token)
  if token == nil then
    return nil, "not attached"
  end
  local bytes, berr = to_bytes(data)
  if not bytes then
    return nil, berr
  end
  return raw_writememory(token, address, bytes, mode or M.defaultMode or 1)
end

-- Typed helpers (little endian, Lua 5.3 string.pack/unpack).
function M.readByte(address, token)
  local s, err = M.readBytes(address, 1, token)
  if not s then return nil, err end
  return (string.unpack("<i1", s))
end

function M.readWord(address, token)
  local s, err = M.readBytes(address, 2, token)
  if not s then return nil, err end
  return (string.unpack("<i2", s))
end

function M.readInteger(address, token)
  local s, err = M.readBytes(address, 4, token)
  if not s then return nil, err end
  return (string.unpack("<i4", s))
end

function M.readQword(address, token)
  local s, err = M.readBytes(address, 8, token)
  if not s then return nil, err end
  return (string.unpack("<i8", s))
end

function M.readFloat(address, token)
  local s, err = M.readBytes(address, 4, token)
  if not s then return nil, err end
  return (string.unpack("<f", s))
end

function M.readDouble(address, token)
  local s, err = M.readBytes(address, 8, token)
  if not s then return nil, err end
  return (string.unpack("<d", s))
end

function M.writeByte(address, value, token)
  return M.writeBytes(address, string.pack("<i1", value), token)
end

function M.writeWord(address, value, token)
  return M.writeBytes(address, string.pack("<i2", value), token)
end

function M.writeInteger(address, value, token)
  return M.writeBytes(address, string.pack("<i4", value), token)
end

function M.writeQword(address, value, token)
  return M.writeBytes(address, string.pack("<i8", value), token)
end

function M.writeFloat(address, value, token)
  return M.writeBytes(address, string.pack("<f", value), token)
end

function M.writeDouble(address, value, token)
  return M.writeBytes(address, string.pack("<d", value), token)
end

-- ---------------------------------------------------------------------------
-- Regions / memory management
-- ---------------------------------------------------------------------------
function M.queryRegion(address, token)
  token = pick_token(token)
  if token == nil then
    return nil, "not attached"
  end
  return raw_queryregion(token, address)
end

-- Walk regions from startAddr to endAddr (MemInfo loop, like VirtualQueryEx).
function M.queryRegions(startAddr, endAddr, token, maxRegions)
  token = pick_token(token)
  if token == nil then
    return nil, "not attached"
  end
  return raw_queryregions(token, startAddr, endAddr, maxRegions or 4096)
end

-- memAlloc(size [, protect [, method [, allocType [, hint [, token]]]]])
--   method: 0 = normal VirtualAllocEx, 1 = section, 2 = commit RW, 3 = direct physical
function M.memAlloc(size, protect, method, allocType, hint, token)
  token = pick_token(token)
  if token == nil then
    return nil, "not attached"
  end
  return raw_memalloc(token, size, protect or 0x04, method or 0, allocType or 0x3000, hint or 0)
end

-- memFree(address [, size [, freeType [, token]]])
function M.memFree(address, size, freeType, token)
  token = pick_token(token)
  if token == nil then
    return nil, "not attached"
  end
  return raw_memfree(token, address, size or 0, freeType or 0x8000)
end

function M.memProtect(address, size, newProtect, token)
  token = pick_token(token)
  if token == nil then
    return nil, "not attached"
  end
  return raw_memprotect(token, address, size, newProtect)
end

function M.mdlAlloc(size, protect, hint, token)
  token = pick_token(token)
  if token == nil then
    return nil, "not attached"
  end
  return raw_mdlalloc(token, size, protect or 0x04, hint or 0)
end

function M.mdlFree(slot, address, token)
  token = pick_token(token)
  if token == nil then
    return nil, "not attached"
  end
  return raw_mdlfree(token, slot or 0xFFFFFFFF, address or 0)
end

-- ---------------------------------------------------------------------------
-- Modules
-- ---------------------------------------------------------------------------
function M.getModule(index, token)
  token = pick_token(token)
  if token == nil then
    return nil, "not attached"
  end
  return raw_getmodule(token, index)
end

function M.moduleList(token, capacity)
  token = pick_token(token)
  if token == nil then
    return nil, "not attached"
  end
  return raw_modulelist(token, capacity or 512)
end

-- Backward-compatible name: returns an array { {baseAddress,size,name}, ... }.
function M.enumModules(token, capacity)
  return M.moduleList(token, capacity)
end

function M.moduleInfo(name, token)
  token = pick_token(token)
  if token == nil then
    return nil, "not attached"
  end
  return raw_moduleinfo(token, name)
end

function M.systemModules(capacity)
  return raw_sysmodules(capacity or 512)
end

-- ---------------------------------------------------------------------------
-- Threads / context (x64 CONTEXT view; no XMM/FPU, see EVODRV_INTERFACE.md)
-- ---------------------------------------------------------------------------
function M.enumerateThreads(token, capacity)
  token = pick_token(token)
  if token == nil then
    return nil, "not attached"
  end
  return raw_enumthreads(token, capacity or 256)
end

function M.suspendThread(tid, token)
  token = pick_token(token)
  if token == nil then
    return nil, "not attached"
  end
  return raw_suspend(token, tid)
end

function M.resumeThread(tid, token)
  token = pick_token(token)
  if token == nil then
    return nil, "not attached"
  end
  return raw_resume(token, tid)
end

function M.getContext(tid, token)
  token = pick_token(token)
  if token == nil then
    return nil, "not attached"
  end
  return raw_getcontext(token, tid)
end

-- Fetches the current context, overlays the fields present in ctx, writes back.
-- This avoids zeroing registers the caller did not mention.
function M.setContext(tid, ctx, token)
  token = pick_token(token)
  if token == nil then
    return nil, "not attached"
  end
  if type(ctx) ~= "table" then
    return nil, "context must be a table"
  end
  local cur, err = raw_getcontext(token, tid)
  if not cur then
    return nil, err
  end
  for k, v in pairs(ctx) do
    cur[k] = v
  end
  return raw_setcontext(token, tid, cur)
end

function M.modifyContext(tid, changes, token)
  return M.setContext(tid, changes, token)
end

-- ---------------------------------------------------------------------------
-- Injection (mode 1 APC, 2 RIP hijack, 3 kernel manual map; alloc 0..3;
--            flags bits: 0x01 抹PE头, 0x02 隐藏模块, 0x04 逐节保护,
--                         0x08 线程伪装, 0x10 抹调试寄存器, 0x20 清栈帧)
-- ---------------------------------------------------------------------------
local function inject_result(r, err)
  if not r then
    return false, err
  end
  if not r.ok then
    return false, string.format("inject failed: reason=%s stage=%s status=0x%08X",
                                tostring(r.reason), tostring(r.stage), r.status or 0), r
  end
  return r
end

function M.injectPath(pid, path, mode, alloc, flags)
  local r, err = raw_injectpath(pid, path, mode or 3, alloc or 0, flags or 0)
  return inject_result(r, err)
end

function M.injectBuffer(pid, data, mode, alloc, flags)
  local bytes, berr = to_bytes(data)
  if not bytes then
    return false, berr
  end
  local r, err = raw_injectbuffer(pid, bytes, mode or 3, alloc or 0, flags or 0)
  return inject_result(r, err)
end

-- ---------------------------------------------------------------------------
-- Handles / physical memory
-- ---------------------------------------------------------------------------
function M.handleList(ownerPid, targetPid, capacity)
  return raw_handlelist(ownerPid or 0, targetPid or 0, capacity or 256)
end

function M.handleDuplicate(sourcePid, handle, desiredAccess, flags)
  return raw_handledup(sourcePid, handle, desiredAccess or 0, flags or 0)
end

function M.readPhysical(physicalAddress, size)
  return raw_readphysical(physicalAddress, size)
end

-- ---------------------------------------------------------------------------
-- Debug protection (mapped onto Veil ProcessHide / ProtectionPolicy)
--   "hide_process"   unlink target from ActiveProcessLinks
--   "block_debugger" deny foreign VM_READ/WRITE/CREATE_THREAD/... via Ob callbacks
--   "anti_attach"    same handle-policy barrier (debugger cannot acquire target)
--   "protect_memory" deny foreign VM_WRITE/VM_OPERATION/CREATE_THREAD
--   "hide_ce"        hide the BlackCat process from process enumeration
-- ---------------------------------------------------------------------------
function M.protect(flags, param, token)
  token = pick_token(token)
  if token == nil then
    return false, "not attached"
  end
  local ok, err = raw_protect(token, flags, param or 0)
  if ok then
    return true
  end
  return false, err
end

function M.unprotect(flags, param, token)
  token = pick_token(token)
  if token == nil then
    return false, "not attached"
  end
  local ok, err = raw_unprotect(token, flags or 0, param or 0)
  if ok then
    return true
  end
  return false, err
end

-- ---------------------------------------------------------------------------
-- Raw DeviceIoControl escape hatch (real Veil IOCTL codes, e.g. 0x0022204C)
-- ---------------------------------------------------------------------------
function M.ioctl(code, indata, outsize)
  return raw_ioctl(code, indata, outsize or 4096)
end

-- Namespace alias: veil.* mirrors evodrv.* (same table).
veil = M