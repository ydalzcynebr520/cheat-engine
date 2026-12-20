--[[============================================================================
  evodrv.lua - EvoDrv driver bridge for Cheat Engine (autorun script)

  Loaded automatically by Cheat Engine at startup (autorun\*.lua).
  It loads plugins\evodrv.dll (the EvoDrv CE plugin) and exposes a friendly
  `evodrv` namespace on top of the low level `evoDrv*` Lua functions.

  If plugins\evodrv.dll or the EvoDrv driver is missing nothing happens:
  the script stays quiet and evodrv.available stays false.

  Typical Lua console usage:
      evodrv.attach(getOpenedProcessID())      -- connect + open target
      local b = evodrv.readBytes(0x140000000, 16)
      evodrv.writeBytes(0x140000000, string.char(0x90, 0x90))
      print(evodrv.readInteger(0x140000000))
      print(evodrv.queryRegion(0x140000000).size)
      evodrv.protect("hide_process,anti_attach")
      evodrv.detach()

  Protocol and driver documentation: evodrv/EVODRV_INTERFACE.md
==============================================================================]]

if evodrv == nil then
  evodrv = {
    available = false,
    connected = false,
    pid       = nil,
    token     = nil,
    pluginid  = nil,
  }

  local function load_bridge()
    if type(loadPlugin) ~= "function" or type(getCheatEngineDir) ~= "function" then
      return false
    end

    local path = getCheatEngineDir() .. "plugins\\evodrv.dll"
    local ok, id = pcall(loadPlugin, path)
    if ok and id ~= nil then
      evodrv.pluginid = id
      return true
    end
    return false
  end

  evodrv.available = load_bridge() and type(evoDrvConnect) == "function"

  if evodrv.available then

    -- Keep private references to the raw plugin functions
    local raw = {
      connect     = evoDrvConnect,
      disconnect  = evoDrvDisconnect,
      isconnected = evoDrvIsConnected,
      getversion  = evoDrvGetVersion,
      openprocess = evoDrvOpenProcess,
      closeprocess = evoDrvCloseProcess,
      readmemory  = evoDrvReadMemory,
      writememory = evoDrvWriteMemory,
      queryregion = evoDrvQueryRegion,
      getmodule   = evoDrvGetModule,
      protect     = evoDrvProtect,
      unprotect   = evoDrvUnprotect,
      ioctl       = evoDrvIoctl,
    }

    local function need_token(token)
      token = token or evodrv.token
      if not token then
        return nil, "not attached: call evodrv.attach(pid) first"
      end
      return token
    end

    local function to_bytes(data)
      if type(data) == "string" then
        return data
      elseif type(data) == "table" then
        local t = {}
        for i = 1, #data do
          t[i] = string.char(data[i] % 256)
        end
        return table.concat(t)
      end
      return nil
    end

    evodrv.connect = function(devname)
      if evodrv.connected then
        return true
      end
      local ok, err = raw.connect(devname)
      if ok then
        evodrv.connected = true
        return true
      end
      return false, err
    end

    evodrv.disconnect = function()
      evodrv.token = nil
      evodrv.pid = nil
      evodrv.connected = false
      return raw.disconnect()
    end

    evodrv.isconnected = function()
      return raw.isconnected() and true or false
    end

    evodrv.version = function()
      return raw.getversion()
    end

    -- evodrv.attach([pid [, access]]) -> token | false, err
    evodrv.attach = function(pid, access)
      if not pid or pid == 0 then
        pid = getOpenedProcessID()
      end
      if not pid or pid == 0 then
        return false, "no pid: open a process in Cheat Engine or pass a pid"
      end

      local ok, err = evodrv.connect()
      if not ok then
        return false, err
      end

      if evodrv.token then
        raw.closeprocess(evodrv.token)
        evodrv.token = nil
      end

      local tok, oerr = raw.openprocess(pid, access or 3)
      if not tok then
        return false, oerr
      end

      evodrv.pid = pid
      evodrv.token = tok
      return tok
    end

    evodrv.detach = function()
      if evodrv.token then
        raw.closeprocess(evodrv.token)
      end
      evodrv.token = nil
      evodrv.pid = nil
      return true
    end

    evodrv.status = function()
      return {
        available = evodrv.available,
        connected = raw.isconnected() and true or false,
        pid       = evodrv.pid,
        token     = evodrv.token,
      }
    end

    evodrv.readBytes = function(address, size, token)
      local tok, err = need_token(token)
      if not tok then return nil, err end
      return raw.readmemory(tok, address, size)
    end

    evodrv.writeBytes = function(address, data, token)
      local tok, err = need_token(token)
      if not tok then return nil, err end
      local bytes = to_bytes(data)
      if not bytes then return nil, "data must be a string or a table of bytes" end
      return raw.writememory(tok, address, bytes)
    end

    evodrv.readByte = function(address)
      local s, err = evodrv.readBytes(address, 1)
      if not s then return nil, err end
      return string.unpack("<I1", s)
    end

    evodrv.readWord = function(address)
      local s, err = evodrv.readBytes(address, 2)
      if not s then return nil, err end
      return string.unpack("<I2", s)
    end

    evodrv.readInteger = function(address)
      local s, err = evodrv.readBytes(address, 4)
      if not s then return nil, err end
      return string.unpack("<I4", s)
    end

    evodrv.readQword = function(address)
      local s, err = evodrv.readBytes(address, 8)
      if not s then return nil, err end
      return string.unpack("<I8", s)
    end

    evodrv.readFloat = function(address)
      local s, err = evodrv.readBytes(address, 4)
      if not s then return nil, err end
      return string.unpack("<f", s)
    end

    evodrv.readDouble = function(address)
      local s, err = evodrv.readBytes(address, 8)
      if not s then return nil, err end
      return string.unpack("<d", s)
    end

    evodrv.writeInteger = function(address, value)
      return evodrv.writeBytes(address, string.pack("<I4", value))
    end

    evodrv.writeQword = function(address, value)
      return evodrv.writeBytes(address, string.pack("<I8", value))
    end

    evodrv.writeFloat = function(address, value)
      return evodrv.writeBytes(address, string.pack("<f", value))
    end

    evodrv.writeDouble = function(address, value)
      return evodrv.writeBytes(address, string.pack("<d", value))
    end

    evodrv.queryRegion = function(address, token)
      local tok, err = need_token(token)
      if not tok then return nil, err end
      return raw.queryregion(tok, address)
    end

    evodrv.getModule = function(index, token)
      local tok, err = need_token(token)
      if not tok then return nil, err end
      return raw.getmodule(tok, index)
    end

    -- evodrv.enumModules([token]) -> array of { baseAddress, size, name }
    evodrv.enumModules = function(token)
      local tok, err = need_token(token)
      if not tok then return nil, err end
      local list = {}
      for i = 0, 4095 do
        local m = raw.getmodule(tok, i)
        if not m then break end
        list[#list + 1] = m
      end
      return list
    end

    -- evodrv.protect(flags [, param [, token]]); flags: int bitmask or string
    -- e.g. "hide_process,anti_attach" / "all"
    evodrv.protect = function(flags, param, token)
      local tok, err = need_token(token)
      if not tok then return false, err end
      local ok, perr = raw.protect(tok, flags, param)
      if ok then return true end
      return false, perr
    end

    evodrv.unprotect = function(flags, param, token)
      local tok, err = need_token(token)
      if not tok then return false, err end
      local ok, perr = raw.unprotect(tok, flags, param)
      if ok then return true end
      return false, perr
    end

    -- raw escape hatch: evodrv.ioctl(code [, inbytes [, outsize]])
    evodrv.ioctl = function(code, indata, outsize)
      return raw.ioctl(code, indata, outsize)
    end

  else
    -- Plugin not loaded: keep the same API surface, fail gracefully.
    local function unavailable()
      return false, "EvoDrv plugin is not available (plugins\\evodrv.dll was not loaded)"
    end
    evodrv.connect = unavailable
    evodrv.disconnect = unavailable
    evodrv.isconnected = function() return false end
    evodrv.attach = unavailable
    evodrv.detach = unavailable
    evodrv.readBytes = unavailable
    evodrv.writeBytes = unavailable
    evodrv.readByte = unavailable
    evodrv.readWord = unavailable
    evodrv.readInteger = unavailable
    evodrv.readQword = unavailable
    evodrv.readFloat = unavailable
    evodrv.readDouble = unavailable
    evodrv.writeInteger = unavailable
    evodrv.writeQword = unavailable
    evodrv.writeFloat = unavailable
    evodrv.writeDouble = unavailable
    evodrv.queryRegion = unavailable
    evodrv.getModule = unavailable
    evodrv.enumModules = unavailable
    evodrv.protect = unavailable
    evodrv.unprotect = unavailable
    evodrv.ioctl = unavailable
  end
end