/*
 * evodrv_plugin.c - Cheat Engine plugin that bridges Lua to the EvoDrv driver
 * ============================================================================
 * The plugin is loaded by Cheat Engine (64-bit) through the autorun script
 * "autorun\evodrv.lua" (loadPlugin("plugins\evodrv.dll")) and registers the
 * following Lua functions:
 *
 *   evoDrvConnect([deviceName])            -> true | false, err
 *   evoDrvDisconnect()                     -> true
 *   evoDrvIsConnected()                    -> boolean
 *   evoDrvGetVersion()                     -> table | nil, err
 *   evoDrvOpenProcess(pid [, access])      -> token | nil, err
 *   evoDrvCloseProcess(token)              -> true | nil, err
 *   evoDrvReadMemory(token, addr, size)    -> string | nil, err
 *   evoDrvWriteMemory(token, addr, data)   -> true | nil, err
 *   evoDrvQueryRegion(token, addr)         -> table | nil, err
 *   evoDrvGetModule(token, index)          -> table | nil, err
 *   evoDrvProtect(token, flags [, param])  -> true | nil, err
 *   evoDrvUnprotect(token [, flags])       -> true | nil, err
 *   evoDrvIoctl(code [, inbuf][, outsize]) -> string | nil, err
 *
 * The wire protocol lives in evodrv_protocol.h and is a DRAFT: when the real
 * driver documentation arrives only constants/structs there (and possibly the
 * request packing below) need to be adjusted, then CI rebuilds everything.
 *
 * Build: MSVC x64, see ci/build_plugin.cmd
 *   - links against Cheat Engine\plugin\lua53-64.lib (CE's Lua 5.3 DLL)
 * ============================================================================
 */

#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS

#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cepluginsdk.h"
#include "evodrv_protocol.h"

#define EVODRV_PLUGIN_NAME      "EvoDrv Driver Bridge v1.0"
#define EVODRV_MAX_RW_SIZE      (64u * 1024u * 1024u)  /* sanity cap: 64 MiB per call */
#define EVODRV_MAX_RAW_OUT_SIZE (16u * 1024u * 1024u)

static ExportedFunctions g_ce;
static HANDLE            g_device = INVALID_HANDLE_VALUE;
static int               g_pluginid = -1;

/* ------------------------------------------------------------------------- */
/* Small helpers                                                             */
/* ------------------------------------------------------------------------- */
static BOOL device_is_open(void)
{
    return (g_device != INVALID_HANDLE_VALUE) && (g_device != NULL);
}

static BOOL evo_ioctl(DWORD code, const void *inbuf, DWORD insize,
                      void *outbuf, DWORD outsize, DWORD *returned)
{
    DWORD ret = 0;

    if (!device_is_open())
    {
        SetLastError(ERROR_DEVICE_NOT_CONNECTED);
        return FALSE;
    }

    if (!DeviceIoControl(g_device, code, (LPVOID)inbuf, insize,
                         outbuf, outsize, &ret, NULL))
        return FALSE;

    if (returned)
        *returned = ret;
    return TRUE;
}

static const char *status_name(evo_u32 st)
{
    switch (st)
    {
    case EVODRV_STATUS_OK:                return "OK";
    case EVODRV_STATUS_ERROR:             return "generic error";
    case EVODRV_STATUS_NOT_SUPPORTED:     return "not supported by driver";
    case EVODRV_STATUS_INVALID_PARAMETER: return "invalid parameter";
    case EVODRV_STATUS_NO_MORE_DATA:      return "no more data";
    case EVODRV_STATUS_ACCESS_DENIED:     return "access denied";
    case EVODRV_STATUS_PROCESS_NOT_FOUND: return "process not found";
    case EVODRV_STATUS_INVALID_TOKEN:     return "invalid token";
    case EVODRV_STATUS_PARTIAL_COPY:      return "partial copy";
    case EVODRV_STATUS_BUFFER_TOO_SMALL:  return "buffer too small";
    case EVODRV_STATUS_TIMEOUT:           return "timeout";
    default:                              return "unknown status";
    }
}

/* pushes (nil, "message") and returns 2 */
static int push_fail(lua_State *L, const char *what)
{
    char msg[512];
    char sys[384];
    DWORD err = GetLastError();
    DWORD n;

    sys[0] = 0;
    n = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                       NULL, err, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                       sys, (DWORD)sizeof(sys), NULL);
    if (n == 0)
    {
        strcpy(sys, "unknown error");
        n = (DWORD)strlen(sys);
    }
    while (n > 0 && (sys[n - 1] == '\r' || sys[n - 1] == '\n' || sys[n - 1] == ' '))
        sys[--n] = 0;

    _snprintf(msg, sizeof(msg) - 1, "%s failed: Win32 error %lu (%s)",
              what, (unsigned long)err, sys);
    msg[sizeof(msg) - 1] = 0;

    lua_pushnil(L);
    lua_pushstring(L, msg);
    return 2;
}

static int push_status_fail(lua_State *L, const char *what, evo_u32 st)
{
    char msg[192];

    _snprintf(msg, sizeof(msg) - 1, "%s failed: %s (status %u)",
              what, status_name(st), (unsigned)st);
    msg[sizeof(msg) - 1] = 0;

    lua_pushnil(L);
    lua_pushstring(L, msg);
    return 2;
}

/* Parses an unsigned 64-bit integer argument. Returns 1 on success, 0 after
 * pushing (nil, error) on failure. */
static int arg_u64(lua_State *L, int idx, const char *name, evo_u64 *out)
{
    int isnum = 0;
    lua_Integer v;

    v = lua_tointegerx(L, idx, &isnum);
    if (!isnum)
    {
        char msg[128];
        _snprintf(msg, sizeof(msg) - 1, "argument '%s' must be an integer", name);
        msg[sizeof(msg) - 1] = 0;
        lua_pushnil(L);
        lua_pushstring(L, msg);
        return 0;
    }
    *out = (evo_u64)v;
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Protect flag parsing ("hide_process,anti_attach" or numeric bit mask)     */
/* ------------------------------------------------------------------------- */
static const struct
{
    const char *name;
    evo_u32     bit;
} g_protect_flags[] =
{
    { "hide_process",   EVODRV_PROTECT_HIDE_PROCESS   },
    { "block_debugger", EVODRV_PROTECT_BLOCK_DEBUGGER },
    { "hide_ce",        EVODRV_PROTECT_HIDE_CE        },
    { "anti_attach",    EVODRV_PROTECT_ANTI_ATTACH    },
    { "protect_memory", EVODRV_PROTECT_PROTECT_MEMORY },
};

/* Returns 1 and stores the mask in *out, or 0 after pushing (nil, error). */
static int parse_protect_flags(lua_State *L, int idx, evo_u32 *out)
{
    int t = lua_type(L, idx);

    if (t == LUA_TNUMBER)
    {
        int isnum = 0;
        lua_Integer v = lua_tointegerx(L, idx, &isnum);
        if (isnum)
        {
            *out = (evo_u32)v;
            return 1;
        }
    }
    else if (t == LUA_TSTRING)
    {
        const char *s = lua_tolstring(L, idx, NULL);
        char buf[256];
        char *p;
        evo_u32 mask = 0;

        _snprintf(buf, sizeof(buf) - 1, "%s", s ? s : "");
        buf[sizeof(buf) - 1] = 0;

        p = buf;
        while (*p)
        {
            char *start;
            int i, found = 0;

            while (*p == ' ' || *p == ',' || *p == '|' || *p == '+')
                p++;
            start = p;
            while (*p && *p != ' ' && *p != ',' && *p != '|' && *p != '+')
                p++;
            if (*p)
                *p++ = 0;
            if (*start == 0)
                continue;

            if (_stricmp(start, "all") == 0)
            {
                mask |= EVODRV_PROTECT_ALL;
                continue;
            }

            for (i = 0; i < (int)(sizeof(g_protect_flags) / sizeof(g_protect_flags[0])); i++)
            {
                if (_stricmp(start, g_protect_flags[i].name) == 0)
                {
                    mask |= g_protect_flags[i].bit;
                    found = 1;
                    break;
                }
            }
            if (!found)
            {
                char msg[160];
                _snprintf(msg, sizeof(msg) - 1, "unknown protect flag '%s'", start);
                msg[sizeof(msg) - 1] = 0;
                lua_pushnil(L);
                lua_pushstring(L, msg);
                return 0;
            }
        }

        *out = mask;
        return 1;
    }

    lua_pushnil(L);
    lua_pushstring(L, "protect flags must be an integer bit mask or a string");
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Lua exposed functions (all cdecl)                                         */
/* ------------------------------------------------------------------------- */
static int l_connect(lua_State *L)
{
    const char *name = EVODRV_DEVICE_NAME_A;

    if (device_is_open())
    {
        lua_pushboolean(L, 1);
        return 1;
    }

    if (lua_type(L, 1) == LUA_TSTRING)
        name = lua_tolstring(L, 1, NULL);

    g_device = CreateFileA(name,
                           GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL,
                           OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL,
                           NULL);
    if (!device_is_open())
    {
        g_device = INVALID_HANDLE_VALUE;
        return push_fail(L, "CreateFile(EvoDrv)");
    }

    lua_pushboolean(L, 1);
    return 1;
}

static int l_disconnect(lua_State *L)
{
    if (device_is_open())
    {
        CloseHandle(g_device);
        g_device = INVALID_HANDLE_VALUE;
    }
    lua_pushboolean(L, 1);
    return 1;
}

static int l_isconnected(lua_State *L)
{
    lua_pushboolean(L, device_is_open() ? 1 : 0);
    return 1;
}

static int l_getversion(lua_State *L)
{
    EVODRV_VERSION_INFO vi;
    DWORD ret = 0;
    char proto[32];

    memset(&vi, 0, sizeof(vi));
    if (!evo_ioctl(IOCTL_EVODRV_GET_VERSION, NULL, 0, &vi, (DWORD)sizeof(vi), &ret))
        return push_fail(L, "IOCTL_EVODRV_GET_VERSION");
    if (ret < sizeof(vi))
    {
        lua_pushnil(L);
        lua_pushstring(L, "IOCTL_EVODRV_GET_VERSION returned a short buffer");
        return 2;
    }

    _snprintf(proto, sizeof(proto) - 1, "%u.%u",
              (unsigned)(vi.protocolVersion >> 16),
              (unsigned)(vi.protocolVersion & 0xFFFFu));
    proto[sizeof(proto) - 1] = 0;

    lua_createtable(L, 0, 7);
    lua_pushstring(L, "protocol");
    lua_pushstring(L, proto);
    lua_settable(L, -3);
    lua_pushstring(L, "protocolVersion");
    lua_pushinteger(L, (lua_Integer)vi.protocolVersion);
    lua_settable(L, -3);
    lua_pushstring(L, "driverVersion");
    lua_pushinteger(L, (lua_Integer)vi.driverVersion);
    lua_settable(L, -3);
    lua_pushstring(L, "capabilities");
    lua_pushinteger(L, (lua_Integer)vi.capabilities);
    lua_settable(L, -3);
    lua_pushstring(L, "flags");
    lua_pushinteger(L, (lua_Integer)vi.flags);
    lua_settable(L, -3);
    lua_pushstring(L, "maxReadSize");
    lua_pushinteger(L, (lua_Integer)vi.maxReadSize);
    lua_settable(L, -3);
    lua_pushstring(L, "maxWriteSize");
    lua_pushinteger(L, (lua_Integer)vi.maxWriteSize);
    lua_settable(L, -3);
    return 1;
}

static int l_openprocess(lua_State *L)
{
    evo_u64 pid = 0, access = EVODRV_PROCESS_ACCESS_ALL;
    EVODRV_OPEN_PROCESS_REQUEST req;
    EVODRV_PROCESS_INFO info;
    DWORD ret = 0;

    if (!arg_u64(L, 1, "pid", &pid))
        return 2;
    if (pid == 0 || pid > 0xFFFFFFFFull)
    {
        lua_pushnil(L);
        lua_pushstring(L, "pid out of range");
        return 2;
    }
    if (lua_gettop(L) >= 2 && lua_type(L, 2) != LUA_TNONE && lua_type(L, 2) != LUA_TNIL)
    {
        if (!arg_u64(L, 2, "access", &access))
            return 2;
    }

    memset(&req, 0, sizeof(req));
    req.pid = (evo_u32)pid;
    req.desiredAccess = (evo_u32)access;

    memset(&info, 0, sizeof(info));
    if (!evo_ioctl(IOCTL_EVODRV_OPEN_PROCESS, &req, (DWORD)sizeof(req),
                   &info, (DWORD)sizeof(info), &ret))
        return push_fail(L, "IOCTL_EVODRV_OPEN_PROCESS");
    if (ret < sizeof(info))
    {
        lua_pushnil(L);
        lua_pushstring(L, "IOCTL_EVODRV_OPEN_PROCESS returned a short buffer");
        return 2;
    }
    if (info.status != EVODRV_STATUS_OK || info.token == 0)
        return push_status_fail(L, "OpenProcess",
                                info.status != EVODRV_STATUS_OK ? info.status : EVODRV_STATUS_ERROR);

    lua_pushinteger(L, (lua_Integer)info.token);
    return 1;
}

static int l_closeprocess(lua_State *L)
{
    evo_u64 token = 0;
    EVODRV_TOKEN_REQUEST req;
    DWORD ret = 0;

    if (!arg_u64(L, 1, "token", &token))
        return 2;

    memset(&req, 0, sizeof(req));
    req.token = token;
    if (!evo_ioctl(IOCTL_EVODRV_CLOSE_PROCESS, &req, (DWORD)sizeof(req), NULL, 0, &ret))
    {
        if (GetLastError() == ERROR_INVALID_FUNCTION) /* driver may not implement close */
        {
            lua_pushboolean(L, 1);
            return 1;
        }
        return push_fail(L, "IOCTL_EVODRV_CLOSE_PROCESS");
    }

    lua_pushboolean(L, 1);
    return 1;
}

static int l_readmemory(lua_State *L)
{
    evo_u64 token = 0, addr = 0, size = 0;
    EVODRV_READ_REQUEST req;
    void *buf;
    DWORD ret = 0;

    if (!arg_u64(L, 1, "token", &token) ||
        !arg_u64(L, 2, "address", &addr) ||
        !arg_u64(L, 3, "size", &size))
        return 2;

    if (size == 0 || size > EVODRV_MAX_RW_SIZE)
    {
        lua_pushnil(L);
        lua_pushstring(L, "size must be between 1 and 67108864 bytes");
        return 2;
    }

    buf = malloc((size_t)size);
    if (!buf)
    {
        lua_pushnil(L);
        lua_pushstring(L, "out of memory");
        return 2;
    }

    memset(&req, 0, sizeof(req));
    req.token = token;
    req.address = addr;
    req.size = (evo_u32)size;

    if (!evo_ioctl(IOCTL_EVODRV_READ_MEMORY, &req, (DWORD)sizeof(req),
                   buf, (DWORD)size, &ret))
    {
        free(buf);
        return push_fail(L, "IOCTL_EVODRV_READ_MEMORY");
    }
    if (ret != (DWORD)size)
    {
        free(buf);
        lua_pushnil(L);
        lua_pushstring(L, "IOCTL_EVODRV_READ_MEMORY returned a short buffer");
        return 2;
    }

    lua_pushlstring(L, (const char *)buf, (size_t)size);
    free(buf);
    return 1;
}

static int l_writememory(lua_State *L)
{
    evo_u64 token = 0, addr = 0;
    const char *data;
    size_t len = 0;
    evo_u8 *buf;
    EVODRV_WRITE_REQUEST *req;
    DWORD ret = 0;

    if (!arg_u64(L, 1, "token", &token) ||
        !arg_u64(L, 2, "address", &addr))
        return 2;

    if (lua_type(L, 3) != LUA_TSTRING)
    {
        lua_pushnil(L);
        lua_pushstring(L, "argument 'data' must be a string of bytes");
        return 2;
    }
    data = lua_tolstring(L, 3, &len);
    if (len == 0 || len > EVODRV_MAX_RW_SIZE)
    {
        lua_pushnil(L);
        lua_pushstring(L, "data length must be between 1 and 67108864 bytes");
        return 2;
    }

    buf = (evo_u8 *)malloc(sizeof(EVODRV_WRITE_REQUEST) + len);
    if (!buf)
    {
        lua_pushnil(L);
        lua_pushstring(L, "out of memory");
        return 2;
    }

    req = (EVODRV_WRITE_REQUEST *)buf;
    memset(req, 0, sizeof(*req));
    req->token = token;
    req->address = addr;
    req->size = (evo_u32)len;
    memcpy(buf + sizeof(EVODRV_WRITE_REQUEST), data, len);

    if (!evo_ioctl(IOCTL_EVODRV_WRITE_MEMORY, buf,
                   (DWORD)(sizeof(EVODRV_WRITE_REQUEST) + len), NULL, 0, &ret))
    {
        free(buf);
        return push_fail(L, "IOCTL_EVODRV_WRITE_MEMORY");
    }

    free(buf);
    lua_pushboolean(L, 1);
    return 1;
}

static int l_queryregion(lua_State *L)
{
    evo_u64 token = 0, addr = 0;
    EVODRV_QUERY_REGION_REQUEST req;
    EVODRV_REGION_INFO info;
    DWORD ret = 0;

    if (!arg_u64(L, 1, "token", &token) ||
        !arg_u64(L, 2, "address", &addr))
        return 2;

    memset(&req, 0, sizeof(req));
    req.token = token;
    req.address = addr;

    memset(&info, 0, sizeof(info));
    if (!evo_ioctl(IOCTL_EVODRV_QUERY_REGION, &req, (DWORD)sizeof(req),
                   &info, (DWORD)sizeof(info), &ret))
        return push_fail(L, "IOCTL_EVODRV_QUERY_REGION");
    if (ret < sizeof(info))
    {
        lua_pushnil(L);
        lua_pushstring(L, "IOCTL_EVODRV_QUERY_REGION returned a short buffer");
        return 2;
    }
    if (info.status != EVODRV_STATUS_OK)
        return push_status_fail(L, "QueryRegion", info.status);

    lua_createtable(L, 0, 5);
    lua_pushstring(L, "baseAddress");
    lua_pushinteger(L, (lua_Integer)info.baseAddress);
    lua_settable(L, -3);
    lua_pushstring(L, "size");
    lua_pushinteger(L, (lua_Integer)info.size);
    lua_settable(L, -3);
    lua_pushstring(L, "protection");
    lua_pushinteger(L, (lua_Integer)info.protection);
    lua_settable(L, -3);
    lua_pushstring(L, "state");
    lua_pushinteger(L, (lua_Integer)info.state);
    lua_settable(L, -3);
    lua_pushstring(L, "regionType");
    lua_pushinteger(L, (lua_Integer)info.regionType);
    lua_settable(L, -3);
    return 1;
}

static int l_getmodule(lua_State *L)
{
    evo_u64 token = 0, index = 0;
    EVODRV_MODULE_REQUEST req;
    EVODRV_MODULE_INFO info;
    DWORD ret = 0;
    char utf8[EVODRV_MODULE_NAME_CHARS * 3 + 1];
    int n;

    if (!arg_u64(L, 1, "token", &token) ||
        !arg_u64(L, 2, "index", &index))
        return 2;
    if (index > 0xFFFFFFFFull)
    {
        lua_pushnil(L);
        lua_pushstring(L, "index out of range");
        return 2;
    }

    memset(&req, 0, sizeof(req));
    req.token = token;
    req.index = (evo_u32)index;

    memset(&info, 0, sizeof(info));
    if (!evo_ioctl(IOCTL_EVODRV_ENUM_MODULES, &req, (DWORD)sizeof(req),
                   &info, (DWORD)sizeof(info), &ret))
        return push_fail(L, "IOCTL_EVODRV_ENUM_MODULES");
    if (ret < sizeof(info))
    {
        lua_pushnil(L);
        lua_pushstring(L, "IOCTL_EVODRV_ENUM_MODULES returned a short buffer");
        return 2;
    }
    if (info.status != EVODRV_STATUS_OK)
        return push_status_fail(L, "GetModule", info.status);

    info.name[EVODRV_MODULE_NAME_CHARS - 1] = 0;
    utf8[0] = 0;
    n = WideCharToMultiByte(CP_UTF8, 0, (const wchar_t *)info.name, -1,
                            utf8, (int)sizeof(utf8), NULL, NULL);
    if (n <= 0)
    {
        utf8[0] = 0;
        utf8[1] = 0;
    }

    lua_createtable(L, 0, 3);
    lua_pushstring(L, "baseAddress");
    lua_pushinteger(L, (lua_Integer)info.baseAddress);
    lua_settable(L, -3);
    lua_pushstring(L, "size");
    lua_pushinteger(L, (lua_Integer)info.size);
    lua_settable(L, -3);
    lua_pushstring(L, "name");
    lua_pushstring(L, utf8);
    lua_settable(L, -3);
    return 1;
}

static int l_protect(lua_State *L)
{
    evo_u64 token = 0, param = 0;
    evo_u32 flags = 0;
    EVODRV_PROTECT_REQUEST req;
    DWORD ret = 0;

    if (!arg_u64(L, 1, "token", &token))
        return 2;
    if (lua_type(L, 2) == LUA_TNONE || lua_type(L, 2) == LUA_TNIL)
    {
        lua_pushnil(L);
        lua_pushstring(L, "missing protect flags");
        return 2;
    }
    if (!parse_protect_flags(L, 2, &flags))
        return 2;
    if (lua_gettop(L) >= 3 && lua_type(L, 3) != LUA_TNONE && lua_type(L, 3) != LUA_TNIL)
    {
        if (!arg_u64(L, 3, "param", &param))
            return 2;
    }

    memset(&req, 0, sizeof(req));
    req.token = token;
    req.param = param;
    req.flags = flags;

    if (!evo_ioctl(IOCTL_EVODRV_PROTECT, &req, (DWORD)sizeof(req), NULL, 0, &ret))
        return push_fail(L, "IOCTL_EVODRV_PROTECT");

    lua_pushboolean(L, 1);
    return 1;
}

static int l_unprotect(lua_State *L)
{
    evo_u64 token = 0, param = 0;
    evo_u32 flags = 0;
    EVODRV_PROTECT_REQUEST req;
    DWORD ret = 0;

    if (!arg_u64(L, 1, "token", &token))
        return 2;
    if (lua_gettop(L) >= 2 && lua_type(L, 2) != LUA_TNONE && lua_type(L, 2) != LUA_TNIL)
    {
        if (!parse_protect_flags(L, 2, &flags))
            return 2;
    }
    if (lua_gettop(L) >= 3 && lua_type(L, 3) != LUA_TNONE && lua_type(L, 3) != LUA_TNIL)
    {
        if (!arg_u64(L, 3, "param", &param))
            return 2;
    }

    memset(&req, 0, sizeof(req));
    req.token = token;
    req.param = param;
    req.flags = flags;

    if (!evo_ioctl(IOCTL_EVODRV_UNPROTECT, &req, (DWORD)sizeof(req), NULL, 0, &ret))
        return push_fail(L, "IOCTL_EVODRV_UNPROTECT");

    lua_pushboolean(L, 1);
    return 1;
}

static int l_ioctl(lua_State *L)
{
    evo_u64 code = 0, outsize = 4096;
    const char *inbuf = NULL;
    size_t insize = 0;
    void *out = NULL;
    DWORD ret = 0;

    if (!arg_u64(L, 1, "code", &code))
        return 2;
    if (code > 0xFFFFFFFFull)
    {
        lua_pushnil(L);
        lua_pushstring(L, "ioctl code out of range");
        return 2;
    }
    if (lua_gettop(L) >= 2 && lua_type(L, 2) != LUA_TNONE && lua_type(L, 2) != LUA_TNIL)
    {
        if (lua_type(L, 2) != LUA_TSTRING)
        {
            lua_pushnil(L);
            lua_pushstring(L, "argument 'inbuf' must be a string or nil");
            return 2;
        }
        inbuf = lua_tolstring(L, 2, &insize);
    }
    if (lua_gettop(L) >= 3 && lua_type(L, 3) != LUA_TNONE && lua_type(L, 3) != LUA_TNIL)
    {
        if (!arg_u64(L, 3, "outsize", &outsize))
            return 2;
    }
    if (outsize == 0 || outsize > EVODRV_MAX_RAW_OUT_SIZE)
    {
        lua_pushnil(L);
        lua_pushstring(L, "outsize out of range");
        return 2;
    }

    out = malloc((size_t)outsize);
    if (!out)
    {
        lua_pushnil(L);
        lua_pushstring(L, "out of memory");
        return 2;
    }

    if (!evo_ioctl((DWORD)code, inbuf, (DWORD)insize, out, (DWORD)outsize, &ret))
    {
        free(out);
        return push_fail(L, "DeviceIoControl(raw)");
    }

    lua_pushlstring(L, (const char *)out, (size_t)ret);
    free(out);
    return 1;
}

/* ------------------------------------------------------------------------- */
/* CE plugin entry points                                                    */
/* ------------------------------------------------------------------------- */
BOOL __stdcall CEPlugin_GetVersion(PPluginVersion pv, int sizeofpluginversion)
{
    if (!pv || sizeofpluginversion < (int)sizeof(PluginVersion))
        return FALSE;
    pv->version = CESDK_VERSION;
    pv->pluginname = EVODRV_PLUGIN_NAME;
    return TRUE;
}

BOOL __stdcall CEPlugin_InitializePlugin(PExportedFunctions ef, int pluginid)
{
    lua_State *L;

    if (!ef || ef->sizeofExportedFunctions != (int)sizeof(ExportedFunctions))
        return FALSE;

    g_ce = *ef;
    g_pluginid = pluginid;
    g_device = INVALID_HANDLE_VALUE;

    L = ef->GetLuaState();
    if (!L)
        return FALSE;

    lua_register(L, "evoDrvConnect",      l_connect);
    lua_register(L, "evoDrvDisconnect",   l_disconnect);
    lua_register(L, "evoDrvIsConnected",  l_isconnected);
    lua_register(L, "evoDrvGetVersion",   l_getversion);
    lua_register(L, "evoDrvOpenProcess",  l_openprocess);
    lua_register(L, "evoDrvCloseProcess", l_closeprocess);
    lua_register(L, "evoDrvReadMemory",   l_readmemory);
    lua_register(L, "evoDrvWriteMemory",  l_writememory);
    lua_register(L, "evoDrvQueryRegion",  l_queryregion);
    lua_register(L, "evoDrvGetModule",    l_getmodule);
    lua_register(L, "evoDrvProtect",      l_protect);
    lua_register(L, "evoDrvUnprotect",    l_unprotect);
    lua_register(L, "evoDrvIoctl",        l_ioctl);

    return TRUE;
}

BOOL __stdcall CEPlugin_DisablePlugin(void)
{
    if (device_is_open())
    {
        CloseHandle(g_device);
        g_device = INVALID_HANDLE_VALUE;
    }
    return TRUE;
}
