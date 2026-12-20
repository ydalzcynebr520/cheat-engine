/*
 * evodrv_plugin.c - BlackCat plugin bridging Lua to the Veil kernel driver
 * ============================================================================
 * Real Veil protocol (driver_base 2.2.0): IOCTL family 0x00222xxx over the
 * per-load device link \\.\VeilDev_XXXXXXXX, plus an optional SHM doorbell
 * channel (not wrapped here; evoDrvIoctl + veilipc::shm definitions are
 * available for scripts that want it).
 *
 * Old DRAFT entry points are all preserved; new raw functions cover the
 * ProcessAttach family, memory management, module/system info, handles,
 * physical reads and path/byte-stream injection.
 *
 * Raw Lua functions registered by CEPlugin_InitializePlugin:
 *   evoDrvConnect([deviceName])                 evoDrvDisconnect()
 *   evoDrvIsConnected()                         evoDrvGetVersion()
 *   evoDrvOpenProcess(pid [, access])           evoDrvCloseProcess(token)
 *   evoDrvQueryProcess(token)                   evoDrvProcessInfo(pid)
 *   evoDrvReadMemory(token, addr, size [, mode])
 *   evoDrvWriteMemory(token, addr, data [, mode])
 *   evoDrvQueryRegion(token, addr)              evoDrvQueryRegions(token, start, end [, max])
 *   evoDrvGetModule(token, index)               evoDrvModuleList(token [, capacity])
 *   evoDrvModuleInfo(token, name)               evoDrvSystemModules([capacity])
 *   evoDrvEnumThreads(token [, capacity])       evoDrvSuspendThread(token, tid)
 *   evoDrvResumeThread(token, tid)              evoDrvGetContext(token, tid)
 *   evoDrvSetContext(token, tid, ctx)           evoDrvInjectPath(pid, path, mode [, alloc [, flags]])
 *   evoDrvInjectBuffer(pid, data, mode [, alloc [, flags]])
 *   evoDrvMemProtect(token, addr, size, prot)   evoDrvMemAlloc(token, size [, prot [, method [, allocType [, hint]]]])
 *   evoDrvMemFree(token, addr [, size [, freeType]])
 *   evoDrvMdlAlloc(token, size [, prot [, hint]]) evoDrvMdlFree(token, slot [, addr])
 *   evoDrvHandleList([owner [, target [, cap]]]) evoDrvHandleDuplicate(srcPid, handle [, access [, flags]])
 *   evoDrvReadPhysical(addr, size)              evoDrvProtect(token, flags [, param])
 *   evoDrvUnprotect(token [, flags [, param]])  evoDrvIoctl(code [, inbuf [, outsize]])
 *
 * Build: MSVC x64 (/TP, /std:c++17), see ci/build_plugin.ps1
 * ============================================================================
 */

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif

#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

#include "cepluginsdk.h"
#include "evodrv_protocol.h"

#define EVODRV_PLUGIN_NAME "EvoDrv Bridge for Veil v2.0"

static ExportedFunctions g_ce;
static HANDLE            g_device = INVALID_HANDLE_VALUE;
static int               g_pluginid = -1;
static std::wstring      g_device_path;
static uint32_t          g_attached_pid = 0;
static int               g_hide_ce = 0;

/* ------------------------------------------------------------------------- */
/* Small helpers                                                             */
/* ------------------------------------------------------------------------- */
static BOOL device_is_open(void)
{
    return (g_device != INVALID_HANDLE_VALUE) && (g_device != NULL);
}

static BOOL veil_ioctl(DWORD code, const void *inbuf, DWORD insize,
                       void *outbuf, DWORD outsize, DWORD *returned)
{
    DWORD ret = 0;

    if (!device_is_open())
    {
        SetLastError(ERROR_DEVICE_NOT_CONNECTED);
        return FALSE;
    }
    if (!DeviceIoControl(g_device, code, const_cast<void *>(inbuf), insize,
                         outbuf, outsize, &ret, NULL))
        return FALSE;
    if (returned)
        *returned = ret;
    return TRUE;
}

static const char *ntstatus_name(uint32_t st)
{
    switch (st)
    {
    case 0x00000000u: return "STATUS_SUCCESS";
    case 0x80000005u: return "STATUS_BUFFER_OVERFLOW";
    case 0x8000000Du: return "STATUS_PARTIAL_COPY";
    case 0xC0000001u: return "STATUS_UNSUCCESSFUL";
    case 0xC0000002u: return "STATUS_NOT_IMPLEMENTED";
    case 0xC000000Bu: return "STATUS_INVALID_CID";
    case 0xC000000Du: return "STATUS_INVALID_PARAMETER";
    case 0xC000000Eu: return "STATUS_NO_SUCH_DEVICE";
    case 0xC0000017u: return "STATUS_NO_MEMORY";
    case 0xC0000022u: return "STATUS_ACCESS_DENIED";
    case 0xC0000023u: return "STATUS_BUFFER_TOO_SMALL";
    case 0xC0000024u: return "STATUS_OBJECT_TYPE_MISMATCH";
    case 0xC0000034u: return "STATUS_OBJECT_NAME_NOT_FOUND";
    case 0xC0000043u: return "STATUS_SHARING_VIOLATION";
    case 0xC000009Au: return "STATUS_INSUFFICIENT_RESOURCES";
    case 0xC00000BBu: return "STATUS_NOT_SUPPORTED";
    case 0xC000010Au: return "STATUS_PROCESS_IS_TERMINATING";
    case 0xC0000184u: return "STATUS_INVALID_DEVICE_STATE";
    case 0xC0000225u: return "STATUS_NOT_FOUND";
    case 0xC0000428u: return "STATUS_INVALID_IMAGE_HASH";
    default:          return "NTSTATUS";
    }
}

/* pushes (nil, "message") and returns 2 */
static int push_fail(lua_State *L, const char *what)
{
    char msg[640];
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

static int push_ntfail(lua_State *L, const char *what, uint32_t status)
{
    char msg[256];

    _snprintf(msg, sizeof(msg) - 1, "%s failed: %s (0x%08lX)",
              what, ntstatus_name(status), (unsigned long)status);
    msg[sizeof(msg) - 1] = 0;

    lua_pushnil(L);
    lua_pushstring(L, msg);
    return 2;
}

static int push_msg_fail(lua_State *L, const char *msg)
{
    lua_pushnil(L);
    lua_pushstring(L, msg);
    return 2;
}

static int arg_u64(lua_State *L, int idx, const char *name, uint64_t *out)
{
    int isnum = 0;
    lua_Integer v;

    if (lua_type(L, idx) != LUA_TNUMBER)
    {
        char msg[128];
        _snprintf(msg, sizeof(msg) - 1, "argument '%s' must be an integer", name);
        msg[sizeof(msg) - 1] = 0;
        lua_pushnil(L);
        lua_pushstring(L, msg);
        return 0;
    }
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
    *out = (uint64_t)v;
    return 1;
}

static int opt_u64(lua_State *L, int idx, uint64_t def, const char *name, uint64_t *out)
{
    if (lua_gettop(L) < idx || lua_type(L, idx) == LUA_TNONE || lua_type(L, idx) == LUA_TNIL)
    {
        *out = def;
        return 1;
    }
    return arg_u64(L, idx, name, out);
}

static int opt_u32(lua_State *L, int idx, uint32_t def, const char *name, uint32_t *out)
{
    uint64_t v = def;
    if (!opt_u64(L, idx, def, name, &v))
        return 0;
    if (v > 0xFFFFFFFFull)
    {
        char msg[128];
        _snprintf(msg, sizeof(msg) - 1, "argument '%s' out of 32-bit range", name);
        msg[sizeof(msg) - 1] = 0;
        lua_pushnil(L);
        lua_pushstring(L, msg);
        return 0;
    }
    *out = (uint32_t)v;
    return 1;
}

static void set_int(lua_State *L, const char *key, lua_Integer v)
{
    lua_pushstring(L, key);
    lua_pushinteger(L, v);
    lua_settable(L, -3);
}

static void set_u64f(lua_State *L, const char *key, uint64_t v)
{
    set_int(L, key, (lua_Integer)v);
}

static void set_str(lua_State *L, const char *key, const char *v)
{
    lua_pushstring(L, key);
    lua_pushstring(L, v ? v : "");
    lua_settable(L, -3);
}

static void set_boolf(lua_State *L, const char *key, int v)
{
    lua_pushstring(L, key);
    lua_pushboolean(L, v ? 1 : 0);
    lua_settable(L, -3);
}

static uint32_t token_pid(uint64_t token)
{
    if (token == 0)
        return g_attached_pid;
    if (token > 0xFFFFFFFFull)
        return 0;
    return (uint32_t)token;
}

static int arg_pid(lua_State *L, int idx, const char *name, uint32_t *pid)
{
    uint64_t v = 0;
    if (!arg_u64(L, idx, name, &v))
        return 0;
    if (v == 0 || v > 0xFFFFFFFFull)
        return push_msg_fail(L, "pid out of range");
    *pid = (uint32_t)v;
    return 1;
}

static int token_to_pid(lua_State *L, uint64_t token, const char *name, uint32_t *pid)
{
    uint32_t p = token_pid(token);
    if (p == 0)
    {
        char msg[160];
        _snprintf(msg, sizeof(msg) - 1, "%s: no target pid (token is 0 and nothing is attached)", name);
        msg[sizeof(msg) - 1] = 0;
        return push_msg_fail(L, msg);
    }
    *pid = p;
    return 1;
}

/* ------------------------------------------------------------------------- */
/* UTF-8 <-> UTF-16 helpers                                                  */
/* ------------------------------------------------------------------------- */
static BOOL utf8_to_wide(const char *s, std::wstring *out)
{
    int need;
    if (!s)
        s = "";
    need = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (need <= 0)
        return FALSE;
    std::vector<wchar_t> buf((size_t)need + 1, L'\0');
    int got = MultiByteToWideChar(CP_UTF8, 0, s, -1, buf.data(), need);
    if (got <= 0)
        return FALSE;
    out->assign(buf.data(), (size_t)(got > 0 ? got - 1 : 0));
    return TRUE;
}

static std::string wide_to_utf8(const wchar_t *w, int chars)
{
    std::string out;
    int need;
    if (!w)
        return out;
    if (chars < 0)
        chars = (int)wcslen(w);
    if (chars == 0)
        return out;
    need = WideCharToMultiByte(CP_UTF8, 0, w, chars, NULL, 0, NULL, NULL);
    if (need <= 0)
        return out;
    out.resize((size_t)need);
    WideCharToMultiByte(CP_UTF8, 0, w, chars, &out[0], need, NULL, NULL);
    return out;
}

static std::string ansi_n(const char *s, size_t maxlen)
{
    size_t n = 0;
    if (!s)
        return "";
    while (n < maxlen && s[n] != '\0')
        n++;
    return std::string(s, n);
}

static std::string wchar_array_to_utf8(const wchar_t *w, size_t maxchars, uint32_t explicit_len)
{
    size_t n = 0;
    if (explicit_len < maxchars)
    {
        n = explicit_len;
    }
    else
    {
        while (n < maxchars && w[n] != L'\0')
            n++;
    }
    while (n > 0 && w[n - 1] == L'\0')
        n--;
    return wide_to_utf8(w, (int)n);
}

/* ------------------------------------------------------------------------- */
/* Device discovery (Veil generates \\.\VeilDev_<8 hex> on every load)       */
/* ------------------------------------------------------------------------- */
static BOOL normalize_device_link(std::wstring *path)
{
    if (path->empty())
        return FALSE;
    if (path->compare(0, 8, L"\\Device\\") == 0)
        path->insert(0, L"\\\\?\\GLOBALROOT");
    return TRUE;
}

static BOOL read_device_link_value(const wchar_t *subkey, std::wstring *out)
{
    wchar_t buf[560];
    DWORD cb = (DWORD)sizeof(buf);
    DWORD type = 0;
    LONG rc = RegGetValueW(HKEY_LOCAL_MACHINE, subkey, EVODRV_DEVICE_LINK_VALUE,
                           RRF_RT_REG_SZ, &type, buf, &cb);
    if (rc != ERROR_SUCCESS || buf[0] == L'\0')
        return FALSE;
    *out = buf;
    return TRUE;
}

static BOOL find_veil_device_path(std::wstring *out)
{
    std::wstring link;

    if (read_device_link_value(EVODRV_REG_PARAMETERS_PATH, &link) ||
        read_device_link_value(EVODRV_REG_SERVICE_PATH, &link))
    {
        if (normalize_device_link(&link))
        {
            *out = link;
            return TRUE;
        }
    }

    /* Fallback: enumerate DOS device links and look for VeilDev_*. */
    {
        std::vector<wchar_t> names(65536, L'\0');
        DWORD n = QueryDosDeviceW(NULL, names.data(), (DWORD)names.size());
        if (n != 0)
        {
            const wchar_t *p = names.data();
            const wchar_t *end = names.data() + n;
            while (p < end)
            {
                size_t len = wcslen(p);
                if (len == 0)
                    break;
                if (wcsncmp(p, EVODRV_DEVICE_STEM, 8) == 0)
                {
                    wchar_t target[512];
                    if (QueryDosDeviceW(p, target, (DWORD)(sizeof(target) / sizeof(target[0]))) != 0 &&
                        wcsstr(target, L"\\Device\\VeilDev_") != NULL)
                    {
                        *out = L"\\\\.\\";
                        out->append(p);
                        return TRUE;
                    }
                }
                p += len + 1;
            }
        }
    }
    return FALSE;
}

/* ------------------------------------------------------------------------- */
/* Protect flag parsing ("hide_process,anti_attach" or numeric bit mask)     */
/* ------------------------------------------------------------------------- */
static const struct
{
    const char *name;
    uint32_t    bit;
} g_protect_flags[] =
{
    { "hide_process",   EVODRV_PROTECT_HIDE_PROCESS   },
    { "block_debugger", EVODRV_PROTECT_BLOCK_DEBUGGER },
    { "hide_ce",        EVODRV_PROTECT_HIDE_CE        },
    { "anti_attach",    EVODRV_PROTECT_ANTI_ATTACH    },
    { "protect_memory", EVODRV_PROTECT_PROTECT_MEMORY },
};

static int parse_protect_flags(lua_State *L, int idx, uint32_t *out)
{
    int t = lua_type(L, idx);

    if (t == LUA_TNUMBER)
    {
        int isnum = 0;
        lua_Integer v = lua_tointegerx(L, idx, &isnum);
        if (isnum)
        {
            *out = (uint32_t)v & 0xFFFFFFFFu;
            return 1;
        }
    }
    else if (t == LUA_TSTRING)
    {
        const char *s = lua_tolstring(L, idx, NULL);
        char buf[256];
        char *p;
        uint32_t mask = 0;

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
                return push_msg_fail(L, msg);
            }
        }

        *out = mask;
        return 1;
    }

    return push_msg_fail(L, "protect flags must be an integer bit mask or a string");
}

/* ------------------------------------------------------------------------- */
/* Shared table builders                                                     */
/* ------------------------------------------------------------------------- */
static void push_region_table(lua_State *L, const veilipc::MemInfoOut *m)
{
    lua_createtable(L, 0, 8);
    set_u64f(L, "baseAddress", m->base);
    set_u64f(L, "size", m->region_size);
    set_int(L, "protection", (lua_Integer)m->protect);
    set_int(L, "state", (lua_Integer)m->state);
    set_int(L, "regionType", (lua_Integer)m->type);
    set_boolf(L, "executable", m->executable);
    set_boolf(L, "privateMem", m->private_mem);
    set_int(L, "status", (lua_Integer)m->status);
}

static void push_attach_info_table(lua_State *L, const veilipc::AttachProcessInfo *info)
{
    lua_createtable(L, 0, 16);
    set_int(L, "pid", (lua_Integer)info->pid);
    set_int(L, "parentPid", (lua_Integer)info->parent_pid);
    set_int(L, "arch", (lua_Integer)info->arch);
    set_str(L, "archName", info->arch == veilipc::kArchX86 ? "x86" : "x64");
    set_boolf(L, "isWow64", info->is_wow64);
    set_int(L, "flags", (lua_Integer)info->flags);
    set_boolf(L, "attached", (info->flags & veilipc::kAttachFlagAttached) != 0);
    set_int(L, "threadCount", (lua_Integer)info->thread_count);
    set_u64f(L, "peb", info->peb);
    set_u64f(L, "peb32", info->peb32);
    set_u64f(L, "imageBase", info->image_base);
    set_u64f(L, "createTime", (uint64_t)info->create_time);
    set_str(L, "imageName", ansi_n(info->image_name, sizeof(info->image_name)).c_str());
    set_str(L, "imagePath", wchar_array_to_utf8(info->image_path, veilipc::kMaxAttachPathChars, 0).c_str());
}

static void push_context_table(lua_State *L, const veilipc::AttachContext *c)
{
    lua_createtable(L, 0, 36);
    set_u64f(L, "rax", c->rax); set_u64f(L, "rbx", c->rbx);
    set_u64f(L, "rcx", c->rcx); set_u64f(L, "rdx", c->rdx);
    set_u64f(L, "rsi", c->rsi); set_u64f(L, "rdi", c->rdi);
    set_u64f(L, "rbp", c->rbp); set_u64f(L, "rsp", c->rsp);
    set_u64f(L, "r8", c->r8);   set_u64f(L, "r9", c->r9);
    set_u64f(L, "r10", c->r10); set_u64f(L, "r11", c->r11);
    set_u64f(L, "r12", c->r12); set_u64f(L, "r13", c->r13);
    set_u64f(L, "r14", c->r14); set_u64f(L, "r15", c->r15);
    set_u64f(L, "rip", c->rip);
    set_u64f(L, "eflags", c->eflags);
    set_u64f(L, "dr0", c->dr0); set_u64f(L, "dr1", c->dr1);
    set_u64f(L, "dr2", c->dr2); set_u64f(L, "dr3", c->dr3);
    set_u64f(L, "dr6", c->dr6); set_u64f(L, "dr7", c->dr7);
    set_int(L, "cs", (lua_Integer)c->cs); set_int(L, "ss", (lua_Integer)c->ss);
    set_int(L, "ds", (lua_Integer)c->ds); set_int(L, "es", (lua_Integer)c->es);
    set_int(L, "fs", (lua_Integer)c->fs); set_int(L, "gs", (lua_Integer)c->gs);
    set_int(L, "valid", (lua_Integer)c->valid);
}

static void push_inject_result(lua_State *L, const veilipc::FnInjectOut *r)
{
    lua_createtable(L, 0, 8);
    set_boolf(L, "ok", r->ok != 0);
    set_int(L, "reason", (lua_Integer)r->reason);
    set_int(L, "stage", (lua_Integer)r->stage);
    set_int(L, "status", (lua_Integer)(int32_t)r->status);
    set_u64f(L, "base", r->base);
    set_int(L, "memSize", (lua_Integer)r->mem_size);
    set_int(L, "used", (lua_Integer)r->used);
}

static int fill_context_from_table(lua_State *L, int idx, veilipc::AttachContext *c)
{
    static const char *const keys[] = {
        "rax", "rbx", "rcx", "rdx", "rsi", "rdi", "rbp", "rsp",
        "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15",
        "rip", "eflags", "dr0", "dr1", "dr2", "dr3", "dr6", "dr7"
    };
    uint64_t *fields[] = {
        &c->rax, &c->rbx, &c->rcx, &c->rdx, &c->rsi, &c->rdi, &c->rbp, &c->rsp,
        &c->r8, &c->r9, &c->r10, &c->r11, &c->r12, &c->r13, &c->r14, &c->r15,
        &c->rip, &c->eflags, &c->dr0, &c->dr1, &c->dr2, &c->dr3, &c->dr6, &c->dr7
    };
    size_t i;

    if (!lua_istable(L, idx))
        return push_msg_fail(L, "context must be a table");

    for (i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
    {
        int isnum = 0;
        lua_pushstring(L, keys[i]);
        lua_gettable(L, idx);
        if (lua_type(L, -1) == LUA_TNUMBER)
        {
            lua_Integer v = lua_tointegerx(L, -1, &isnum);
            if (isnum)
                *fields[i] = (uint64_t)v;
        }
        lua_pop(L, 1);
    }
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Connection layer                                                          */
/* ------------------------------------------------------------------------- */
static int l_connect(lua_State *L)
{
    std::wstring path;

    if (device_is_open())
    {
        lua_pushboolean(L, 1);
        return 1;
    }

    if (lua_gettop(L) >= 1 && lua_type(L, 1) == LUA_TSTRING)
    {
        const char *s = lua_tolstring(L, 1, NULL);
        if (s && s[0] != '\0')
        {
            if (!utf8_to_wide(s, &path))
                return push_msg_fail(L, "device name is not valid UTF-8");
        }
    }
    if (path.empty())
    {
        if (!find_veil_device_path(&path))
            return push_msg_fail(L,
                "Veil device not found: driver is not loaded, or HKLM\\SYSTEM\\CurrentControlSet\\Services\\Veil\\Parameters\\DeviceLink is missing");
    }

    g_device = CreateFileW(path.c_str(),
                           GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL,
                           OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL,
                           NULL);
    if (!device_is_open())
    {
        g_device = INVALID_HANDLE_VALUE;
        if (GetLastError() == ERROR_ACCESS_DENIED)
        {
            lua_pushnil(L);
            lua_pushstring(L, "CreateFile(Veil device) failed: access denied - run BlackCat as Administrator");
            return 2;
        }
        return push_fail(L, "CreateFile(Veil device)");
    }

    g_device_path = path;
    g_attached_pid = 0;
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
    g_attached_pid = 0;
    g_device_path.clear();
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
    std::string dev;

    if (!device_is_open())
    {
        SetLastError(ERROR_DEVICE_NOT_CONNECTED);
        return push_fail(L, "GetVersion");
    }
    dev = wide_to_utf8(g_device_path.c_str(), -1);

    lua_createtable(L, 0, 12);
    set_str(L, "protocol", "veil-2.2.0");
    set_int(L, "protocolVersion", (lua_Integer)EVODRV_PROTOCOL_VERSION);
    set_int(L, "driverVersion", (lua_Integer)0x00020200u);
    set_int(L, "capabilities", (lua_Integer)EVODRV_CAP_ALL);
    set_int(L, "flags", 0);
    set_int(L, "maxReadSize", (lua_Integer)EVODRV_MAX_RW_SIZE);
    set_int(L, "maxWriteSize", (lua_Integer)EVODRV_MAX_RW_SIZE);
    set_int(L, "maxImageBytes", (lua_Integer)EVODRV_MAX_IMAGE_BYTES);
    set_str(L, "channel", "ioctl");
    set_str(L, "device", dev.c_str());
    set_str(L, "service", "Veil");
    set_str(L, "note", "Veil has no GET_VERSION IOCTL; fields are synthesised from protocol generation 2.2.0");
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Process attach / threads / context (kIoctlProcessAttach = 0x0022204C)     */
/* ------------------------------------------------------------------------- */
static int l_openprocess(lua_State *L)
{
    uint32_t pid = 0;
    veilipc::ProcessAttachIn req;
    veilipc::ProcessAttachOut out;
    DWORD ret = 0;

    if (!arg_pid(L, 1, "pid", &pid))
        return 2;
    /* The 2nd "access" argument is accepted for backward compatibility only. */

    memset(&req, 0, sizeof(req));
    req.action = veilipc::kAttachActionAttach;
    req.pid = pid;
    memset(&out, 0, sizeof(out));
    if (!veil_ioctl(veilipc::kIoctlProcessAttach, &req, (DWORD)sizeof(req),
                    &out, (DWORD)sizeof(out), &ret))
        return push_fail(L, "IOCTL ProcessAttach(Attach)");
    if (ret < sizeof(out))
        return push_msg_fail(L, "IOCTL ProcessAttach(Attach) returned a short buffer");
    if (out.status != 0)
        return push_ntfail(L, "Attach", (uint32_t)out.status);

    g_attached_pid = out.pid != 0 ? out.pid : pid;
    lua_pushinteger(L, (lua_Integer)g_attached_pid);
    return 1;
}

static int l_closeprocess(lua_State *L)
{
    uint64_t token = 0;
    veilipc::ProcessAttachIn req;
    veilipc::ProcessAttachOut out;
    DWORD ret = 0;

    if (!arg_u64(L, 1, "token", &token))
        return 2;

    memset(&req, 0, sizeof(req));
    req.action = veilipc::kAttachActionDetach;
    memset(&out, 0, sizeof(out));
    if (!veil_ioctl(veilipc::kIoctlProcessAttach, &req, (DWORD)sizeof(req),
                    &out, (DWORD)sizeof(out), &ret))
        return push_fail(L, "IOCTL ProcessAttach(Detach)");
    if (out.status != 0)
        return push_ntfail(L, "Detach", (uint32_t)out.status);

    if (token == 0 || (uint32_t)token == g_attached_pid)
        g_attached_pid = 0;
    lua_pushboolean(L, 1);
    return 1;
}

static int l_queryprocess(lua_State *L)
{
    uint64_t token = 0;
    veilipc::ProcessAttachIn req;
    veilipc::ProcessAttachOut out;
    DWORD ret = 0;

    if (!opt_u64(L, 1, 0, "token", &token))
        return 2;

    memset(&req, 0, sizeof(req));
    req.action = veilipc::kAttachActionQuery;
    req.pid = 0;
    memset(&out, 0, sizeof(out));
    if (!veil_ioctl(veilipc::kIoctlProcessAttach, &req, (DWORD)sizeof(req),
                    &out, (DWORD)sizeof(out), &ret))
        return push_fail(L, "IOCTL ProcessAttach(Query)");
    if (out.status != 0)
        return push_ntfail(L, "QueryAttachedProcess", (uint32_t)out.status);
    if (out.pid != 0)
        g_attached_pid = out.pid;
    push_attach_info_table(L, &out.u.info);
    return 1;
}

static int l_processinfo(lua_State *L)
{
    uint64_t pidArg = 0;
    veilipc::ProcessInfoIn req;
    veilipc::ProcessInfoOut out;
    DWORD ret = 0;

    if (!opt_u64(L, 1, 0, "pid", &pidArg))
        return 2;
    if (pidArg == 0)
        pidArg = g_attached_pid;
    if (pidArg == 0 || pidArg > 0xFFFFFFFFull)
        return push_msg_fail(L, "ProcessInfo: valid pid required");

    memset(&req, 0, sizeof(req));
    req.pid = (uint32_t)pidArg;
    memset(&out, 0, sizeof(out));
    if (!veil_ioctl(veilipc::kIoctlProcessInfo, &req, (DWORD)sizeof(req),
                    &out, (DWORD)sizeof(out), &ret))
        return push_fail(L, "IOCTL ProcessInfo");
    if (ret < sizeof(out))
        return push_msg_fail(L, "IOCTL ProcessInfo returned a short buffer");

    lua_createtable(L, 0, 9);
    set_int(L, "pid", (lua_Integer)pidArg);
    set_u64f(L, "imageBase", out.image_base);
    set_u64f(L, "peb", out.peb);
    set_u64f(L, "peb32", out.peb32);
    set_int(L, "arch", (lua_Integer)out.arch);
    set_str(L, "archName", out.arch == veilipc::kArchX86 ? "x86" : "x64");
    set_boolf(L, "isWow64", out.is_wow64 != 0);
    return 1;
}

static int l_enumthreads(lua_State *L)
{
    uint64_t token = 0;
    uint32_t pid = 0, cap = 256;
    veilipc::ProcessAttachIn req;
    std::vector<uint8_t> outbuf;
    veilipc::ProcessAttachOut *out;
    DWORD ret = 0;
    uint32_t i, count;

    if (!opt_u64(L, 1, 0, "token", &token))
        return 2;
    if (!token_to_pid(L, token, "EnumThreads", &pid))
        return 2;
    if (!opt_u32(L, 2, 256, "capacity", &cap))
        return 2;
    if (cap == 0)
        cap = 1;
    if (cap > veilipc::kMaxAttachThreads)
        cap = veilipc::kMaxAttachThreads;

    outbuf.assign(sizeof(veilipc::ProcessAttachOut) +
                  (size_t)cap * sizeof(veilipc::AttachThreadEntry), 0);
    out = reinterpret_cast<veilipc::ProcessAttachOut *>(outbuf.data());

    memset(&req, 0, sizeof(req));
    req.action = veilipc::kAttachActionThreads;
    req.pid = 0;
    if (!veil_ioctl(veilipc::kIoctlProcessAttach, &req, (DWORD)sizeof(req),
                    out, (DWORD)outbuf.size(), &ret))
        return push_fail(L, "IOCTL ProcessAttach(Threads)");
    if (ret < sizeof(veilipc::ProcessAttachOut))
        return push_msg_fail(L, "IOCTL ProcessAttach(Threads) returned a short buffer");
    if (out->status != 0)
        return push_ntfail(L, "EnumThreads", (uint32_t)out->status);

    count = out->u.threads.count;
    if (count > cap)
        count = cap;

    lua_createtable(L, (int)count, 4);
    for (i = 0; i < count; i++)
    {
        const veilipc::AttachThreadEntry *e =
            reinterpret_cast<const veilipc::AttachThreadEntry *>(outbuf.data() + sizeof(veilipc::ProcessAttachOut)) + i;
        lua_createtable(L, 0, 8);
        set_int(L, "tid", (lua_Integer)e->tid);
        set_int(L, "state", (lua_Integer)e->state);
        set_int(L, "waitReason", (lua_Integer)e->wait_reason);
        set_int(L, "priority", (lua_Integer)e->priority);
        set_int(L, "basePriority", (lua_Integer)e->base_priority);
        set_u64f(L, "startAddress", e->start_address);
        set_u64f(L, "createTime", (uint64_t)e->create_time);
        lua_rawseti(L, -2, (lua_Integer)(i + 1));
    }
    set_int(L, "pid", (lua_Integer)out->pid);
    set_int(L, "total", (lua_Integer)out->u.threads.total);
    set_boolf(L, "truncated", out->u.threads.truncated != 0);
    return 1;
}

static int attach_thread_action(lua_State *L, uint32_t action, const char *what, int has_ctx)
{
    uint64_t token = 0, tidArg = 0;
    veilipc::ProcessAttachIn req;
    veilipc::ProcessAttachOut out;
    DWORD ret = 0;

    if (!arg_u64(L, 1, "token", &token))
        return 2;
    if (!arg_u64(L, 2, "tid", &tidArg))
        return 2;
    if (tidArg == 0 || tidArg > 0xFFFFFFFFull)
        return push_msg_fail(L, "tid out of range");

    memset(&req, 0, sizeof(req));
    req.action = action;
    req.pid = 0;
    req.tid = (uint32_t)tidArg;
    if (has_ctx && !fill_context_from_table(L, 3, &req.context))
        return 2;

    memset(&out, 0, sizeof(out));
    if (!veil_ioctl(veilipc::kIoctlProcessAttach, &req, (DWORD)sizeof(req),
                    &out, (DWORD)sizeof(out), &ret))
        return push_fail(L, what);
    if (out.status != 0)
        return push_ntfail(L, what, (uint32_t)out.status);

    if (action == veilipc::kAttachActionGetContext)
    {
        push_context_table(L, &out.u.context);
        return 1;
    }
    if (action == veilipc::kAttachActionSetContext)
    {
        lua_pushboolean(L, 1);
        return 1;
    }
    lua_pushinteger(L, (lua_Integer)out.previous_suspend_count);
    return 1;
}

static int l_suspendthread(lua_State *L)
{
    return attach_thread_action(L, veilipc::kAttachActionThreadSuspend,
                                "IOCTL ProcessAttach(ThreadSuspend)", 0);
}

static int l_resumethread(lua_State *L)
{
    return attach_thread_action(L, veilipc::kAttachActionThreadResume,
                                "IOCTL ProcessAttach(ThreadResume)", 0);
}

static int l_getcontext(lua_State *L)
{
    return attach_thread_action(L, veilipc::kAttachActionGetContext,
                                "IOCTL ProcessAttach(GetContext)", 0);
}

static int l_setcontext(lua_State *L)
{
    return attach_thread_action(L, veilipc::kAttachActionSetContext,
                                "IOCTL ProcessAttach(SetContext)", 1);
}

/* ------------------------------------------------------------------------- */
/* Read / Write / MemInfo                                                    */
/* ------------------------------------------------------------------------- */
static int l_readmemory(lua_State *L)
{
    uint64_t token = 0, addr = 0, size = 0, modeArg = veilipc::kMemModeVirtual;
    uint32_t pid = 0, mode = 0;
    std::string data;

    if (!arg_u64(L, 1, "token", &token) ||
        !arg_u64(L, 2, "address", &addr) ||
        !arg_u64(L, 3, "size", &size))
        return 2;
    if (!opt_u64(L, 4, veilipc::kMemModeVirtual, "mode", &modeArg))
        return 2;
    if (size == 0 || size > (uint64_t)EVODRV_MAX_IMAGE_BYTES)
        return push_msg_fail(L, "size must be between 1 and 67108864 bytes");
    if (modeArg < 1 || modeArg > veilipc::kMemModeMax)
        return push_msg_fail(L, "mode must be 1..6");
    mode = (uint32_t)modeArg;
    if (!token_to_pid(L, token, "ReadMemory", &pid))
        return 2;

    data.reserve((size_t)(size > 0x100000 ? 0x100000 : size));
    {
        uint64_t off = 0;
        while (off < size)
        {
            uint32_t chunk = (uint32_t)((size - off) > EVODRV_MAX_RW_SIZE ? EVODRV_MAX_RW_SIZE : (size - off));
            veilipc::ReadIn req;
            std::vector<uint8_t> outbuf(sizeof(veilipc::ReadOut) + chunk, 0);
            veilipc::ReadOut *ro = reinterpret_cast<veilipc::ReadOut *>(outbuf.data());
            DWORD ret = 0;

            memset(&req, 0, sizeof(req));
            req.pid = pid;
            req.size = chunk;
            req.address = addr + off;
            req.mode = mode;
            if (!veil_ioctl(veilipc::kIoctlRead, &req, (DWORD)sizeof(req),
                            outbuf.data(), (DWORD)outbuf.size(), &ret))
                return push_fail(L, "IOCTL Read");
            if (ret < sizeof(veilipc::ReadOut))
                return push_msg_fail(L, "IOCTL Read returned a short buffer");
            if (ro->transferred > chunk)
                return push_msg_fail(L, "IOCTL Read reported more bytes than requested");
            if (ro->transferred != chunk)
            {
                char msg[160];
                _snprintf(msg, sizeof(msg) - 1, "short read: got %lu of %lu bytes at 0x%llX",
                          (unsigned long)ro->transferred, (unsigned long)chunk,
                          (unsigned long long)(addr + off));
                msg[sizeof(msg) - 1] = 0;
                return push_msg_fail(L, msg);
            }
            data.append(reinterpret_cast<const char *>(outbuf.data() + sizeof(veilipc::ReadOut)), chunk);
            off += chunk;
        }
    }
    lua_pushlstring(L, data.data(), data.size());
    return 1;
}

static int l_writememory(lua_State *L)
{
    uint64_t token = 0, addr = 0, modeArg = veilipc::kMemModeVirtual;
    uint32_t pid = 0, mode = 0;
    const char *data;
    size_t len = 0;

    if (!arg_u64(L, 1, "token", &token) ||
        !arg_u64(L, 2, "address", &addr))
        return 2;
    if (lua_type(L, 3) != LUA_TSTRING)
        return push_msg_fail(L, "argument 'data' must be a string of bytes");
    data = lua_tolstring(L, 3, &len);
    if (len == 0 || len > (size_t)EVODRV_MAX_IMAGE_BYTES)
        return push_msg_fail(L, "data length must be between 1 and 67108864 bytes");
    if (!opt_u64(L, 4, veilipc::kMemModeVirtual, "mode", &modeArg))
        return 2;
    if (modeArg < 1 || modeArg > veilipc::kMemModeMax)
        return push_msg_fail(L, "mode must be 1..6");
    mode = (uint32_t)modeArg;
    if (!token_to_pid(L, token, "WriteMemory", &pid))
        return 2;

    {
        size_t off = 0;
        while (off < len)
        {
            uint32_t chunk = (uint32_t)((len - off) > EVODRV_MAX_RW_SIZE ? EVODRV_MAX_RW_SIZE : (len - off));
            std::vector<uint8_t> inbuf(sizeof(veilipc::WriteIn) + chunk, 0);
            veilipc::WriteIn *req = reinterpret_cast<veilipc::WriteIn *>(inbuf.data());
            DWORD ret = 0;

            req->pid = pid;
            req->size = chunk;
            req->address = addr + off;
            req->mode = mode;
            memcpy(inbuf.data() + sizeof(veilipc::WriteIn), data + off, chunk);
            if (!veil_ioctl(veilipc::kIoctlWrite, inbuf.data(), (DWORD)inbuf.size(),
                            NULL, 0, &ret))
                return push_fail(L, "IOCTL Write");
            off += chunk;
        }
    }
    lua_pushboolean(L, 1);
    return 1;
}

static int l_queryregion(lua_State *L)
{
    uint64_t token = 0, addr = 0;
    uint32_t pid = 0;
    veilipc::MemInfoIn req;
    veilipc::MemInfoOut out;
    DWORD ret = 0;

    if (!arg_u64(L, 1, "token", &token) ||
        !arg_u64(L, 2, "address", &addr))
        return 2;
    if (!token_to_pid(L, token, "QueryRegion", &pid))
        return 2;

    memset(&req, 0, sizeof(req));
    req.pid = pid;
    req.address = addr;
    memset(&out, 0, sizeof(out));
    if (!veil_ioctl(veilipc::kIoctlMemInfo, &req, (DWORD)sizeof(req),
                    &out, (DWORD)sizeof(out), &ret))
        return push_fail(L, "IOCTL MemInfo");
    if (ret < sizeof(out))
        return push_msg_fail(L, "IOCTL MemInfo returned a short buffer");
    if (out.status != 0)
        return push_ntfail(L, "MemInfo", (uint32_t)out.status);

    push_region_table(L, &out);
    return 1;
}

static int l_queryregions(lua_State *L)
{
    uint64_t token = 0, start = 0, end = 0;
    uint32_t pid = 0, maxRegions = 4096;
    uint64_t addr;
    uint32_t count = 0;
    int truncated = 0;

    if (!arg_u64(L, 1, "token", &token) ||
        !arg_u64(L, 2, "start", &start) ||
        !arg_u64(L, 3, "end", &end))
        return 2;
    if (!opt_u32(L, 4, 4096, "maxRegions", &maxRegions))
        return 2;
    if (maxRegions == 0)
        return push_msg_fail(L, "maxRegions must be >= 1");
    if (!token_to_pid(L, token, "QueryRegions", &pid))
        return 2;

    lua_createtable(L, 0, 4);
    addr = start;
    while (addr < end)
    {
        veilipc::MemInfoIn req;
        veilipc::MemInfoOut out;
        DWORD ret = 0;
        uint64_t next;

        if (count >= maxRegions)
        {
            truncated = 1;
            break;
        }
        memset(&req, 0, sizeof(req));
        req.pid = pid;
        req.address = addr;
        memset(&out, 0, sizeof(out));
        if (!veil_ioctl(veilipc::kIoctlMemInfo, &req, (DWORD)sizeof(req),
                        &out, (DWORD)sizeof(out), &ret))
        {
            lua_pop(L, 1);
            return push_fail(L, "IOCTL MemInfo");
        }
        if (ret < sizeof(out) || out.status != 0)
        {
            if (count == 0)
            {
                lua_pop(L, 1);
                return push_ntfail(L, "MemInfo", (uint32_t)(ret < sizeof(out) ? 0xC0000023u : out.status));
            }
            truncated = 1;
            break;
        }
        push_region_table(L, &out);
        lua_rawseti(L, -2, (lua_Integer)(count + 1));
        count++;
        next = out.base + out.region_size;
        if (out.region_size == 0 || next <= addr)
            break;
        addr = next;
    }
    set_int(L, "count", (lua_Integer)count);
    set_boolf(L, "truncated", truncated);
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Modules / system modules                                                  */
/* ------------------------------------------------------------------------- */
static int fetch_module_list(lua_State *L, uint32_t pid, uint32_t capacity,
                             veilipc::ModuleListOut *summary,
                             std::vector<veilipc::ModuleListEntry> *entries)
{
    veilipc::ModuleListIn req;
    DWORD ret = 0;
    DWORD outSize;

    memset(&req, 0, sizeof(req));
    req.pid = pid;
    req.capacity = capacity;
    memset(summary, 0, sizeof(*summary));
    entries->assign(capacity, veilipc::ModuleListEntry());
    outSize = (DWORD)(sizeof(veilipc::ModuleListOut) + (size_t)capacity * sizeof(veilipc::ModuleListEntry));
    {
        std::vector<uint8_t> buf(outSize, 0);
        if (!veil_ioctl(veilipc::kIoctlModuleList, &req, (DWORD)sizeof(req),
                        buf.data(), outSize, &ret))
            return push_fail(L, "IOCTL ModuleList");
        if (ret < sizeof(veilipc::ModuleListOut))
            return push_msg_fail(L, "IOCTL ModuleList returned a short buffer");
        memcpy(summary, buf.data(), sizeof(*summary));
        if (summary->count > capacity)
            summary->count = capacity;
        if (summary->count != 0)
            memcpy(entries->data(), buf.data() + sizeof(veilipc::ModuleListOut),
                   (size_t)summary->count * sizeof(veilipc::ModuleListEntry));
    }
    return 1;
}

static int l_modulelist(lua_State *L)
{
    uint64_t token = 0;
    uint32_t pid = 0, cap = 512;
    veilipc::ModuleListOut summary;
    std::vector<veilipc::ModuleListEntry> entries;
    uint32_t i;

    if (!opt_u64(L, 1, 0, "token", &token))
        return 2;
    if (!token_to_pid(L, token, "ModuleList", &pid))
        return 2;
    if (!opt_u32(L, 2, 512, "capacity", &cap))
        return 2;
    if (cap == 0)
        cap = 1;
    if (cap > veilipc::kMaxModuleListEntries)
        cap = veilipc::kMaxModuleListEntries;
    if (fetch_module_list(L, pid, cap, &summary, &entries) != 1)
        return 2;

    lua_createtable(L, (int)summary.count, 4);
    for (i = 0; i < summary.count; i++)
    {
        const veilipc::ModuleListEntry *e = &entries[i];
        lua_createtable(L, 0, 4);
        set_u64f(L, "baseAddress", e->base);
        set_u64f(L, "size", e->size);
        set_str(L, "name", wchar_array_to_utf8(e->name, veilipc::kMaxModuleListChars, e->name_length).c_str());
        lua_rawseti(L, -2, (lua_Integer)(i + 1));
    }
    set_int(L, "arch", (lua_Integer)summary.arch);
    set_boolf(L, "truncated", summary.truncated != 0);
    return 1;
}

static int l_getmodule(lua_State *L)
{
    uint64_t token = 0, index = 0;
    uint32_t pid = 0;
    veilipc::ModuleListOut summary;
    std::vector<veilipc::ModuleListEntry> entries;

    if (!arg_u64(L, 1, "token", &token) ||
        !arg_u64(L, 2, "index", &index))
        return 2;
    if (!token_to_pid(L, token, "GetModule", &pid))
        return 2;
    if (fetch_module_list(L, pid, veilipc::kMaxModuleListEntries, &summary, &entries) != 1)
        return 2;
    if (index >= summary.count)
        return push_msg_fail(L, "module index out of range");

    {
        const veilipc::ModuleListEntry *e = &entries[(size_t)index];
        lua_createtable(L, 0, 4);
        set_u64f(L, "baseAddress", e->base);
        set_u64f(L, "size", e->size);
        set_str(L, "name", wchar_array_to_utf8(e->name, veilipc::kMaxModuleListChars, e->name_length).c_str());
        return 1;
    }
}

static int l_moduleinfo(lua_State *L)
{
    uint64_t token = 0;
    uint32_t pid = 0;
    const char *name = "";
    std::wstring wname;
    veilipc::ModuleInfoIn req;
    veilipc::ModuleInfoOut out;
    DWORD ret = 0;

    if (!arg_u64(L, 1, "token", &token))
        return 2;
    if (lua_gettop(L) >= 2 && lua_type(L, 2) != LUA_TNONE && lua_type(L, 2) != LUA_TNIL)
    {
        if (lua_type(L, 2) != LUA_TSTRING)
            return push_msg_fail(L, "module name must be a string or nil");
        name = lua_tolstring(L, 2, NULL);
    }
    if (!token_to_pid(L, token, "ModuleInfo", &pid))
        return 2;
    if (!utf8_to_wide(name, &wname))
        return push_msg_fail(L, "module name is not valid UTF-8");
    if (wname.size() >= 64)
        return push_msg_fail(L, "module name too long (max 63 UTF-16 chars)");

    memset(&req, 0, sizeof(req));
    req.pid = pid;
    req.name_length = (uint32_t)wname.size();
    if (!wname.empty())
        memcpy(req.name, wname.data(), wname.size() * sizeof(wchar_t));
    memset(&out, 0, sizeof(out));
    if (!veil_ioctl(veilipc::kIoctlModuleInfo, &req, (DWORD)sizeof(req),
                    &out, (DWORD)sizeof(out), &ret))
        return push_fail(L, "IOCTL ModuleInfo");
    if (ret < sizeof(out))
        return push_msg_fail(L, "IOCTL ModuleInfo returned a short buffer");
    if (!out.found)
        return push_msg_fail(L, "module not found");

    lua_createtable(L, 0, 4);
    set_u64f(L, "baseAddress", out.base);
    set_u64f(L, "size", out.size);
    set_int(L, "arch", (lua_Integer)out.arch);
    set_boolf(L, "found", 1);
    return 1;
}

static int l_systemmodules(lua_State *L)
{
    uint32_t cap = 512;
    veilipc::SystemModuleListIn req;
    std::vector<uint8_t> outbuf;
    veilipc::SystemModuleListOut *summary;
    DWORD ret = 0;
    uint32_t i, count;

    if (!opt_u32(L, 1, 512, "capacity", &cap))
        return 2;
    if (cap == 0)
        cap = 1;
    if (cap > veilipc::kMaxKernelModules)
        cap = veilipc::kMaxKernelModules;

    memset(&req, 0, sizeof(req));
    req.capacity = cap;
    outbuf.assign(sizeof(veilipc::SystemModuleListOut) +
                  (size_t)cap * sizeof(veilipc::SystemModuleEntry), 0);
    summary = reinterpret_cast<veilipc::SystemModuleListOut *>(outbuf.data());
    if (!veil_ioctl(veilipc::kIoctlSystemModules, &req, (DWORD)sizeof(req),
                    outbuf.data(), (DWORD)outbuf.size(), &ret))
        return push_fail(L, "IOCTL SystemModules");
    if (ret < sizeof(veilipc::SystemModuleListOut))
        return push_msg_fail(L, "IOCTL SystemModules returned a short buffer");

    count = summary->count;
    if (count > cap)
        count = cap;

    lua_createtable(L, (int)count, 3);
    for (i = 0; i < count; i++)
    {
        const veilipc::SystemModuleEntry *e =
            reinterpret_cast<const veilipc::SystemModuleEntry *>(outbuf.data() + sizeof(veilipc::SystemModuleListOut)) + i;
        lua_createtable(L, 0, 6);
        set_u64f(L, "imageBase", e->image_base);
        set_u64f(L, "imageSize", e->image_size);
        set_int(L, "loadOrder", (lua_Integer)e->load_order);
        set_int(L, "flags", (lua_Integer)e->flags);
        set_str(L, "name", wchar_array_to_utf8(e->path, veilipc::kMaxKernelModulePathChars, e->name_length).c_str());
        lua_rawseti(L, -2, (lua_Integer)(i + 1));
    }
    set_u64f(L, "total", summary->total);
    set_boolf(L, "truncated", summary->truncated != 0);
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Memory management (kIoctlMemory = 0x0022200C)                             */
/* ------------------------------------------------------------------------- */
static int mem_call(lua_State *L, const veilipc::MemoryIn *req, const char *what,
                    veilipc::MemoryOut *out)
{
    DWORD ret = 0;
    memset(out, 0, sizeof(*out));
    if (!veil_ioctl(veilipc::kIoctlMemory, req, (DWORD)sizeof(*req),
                    out, (DWORD)sizeof(*out), &ret))
        return push_fail(L, what);
    if (ret < sizeof(*out))
        return push_msg_fail(L, "IOCTL Memory returned a short buffer");
    if (out->status != 0)
        return push_ntfail(L, what, (uint32_t)out->status);
    return 0;
}

static int l_memprotect(lua_State *L)
{
    uint64_t token = 0, addr = 0, size = 0, newProt = 0;
    uint32_t pid = 0;
    veilipc::MemoryIn req;
    veilipc::MemoryOut out;
    int rc;

    if (!arg_u64(L, 1, "token", &token) ||
        !arg_u64(L, 2, "address", &addr) ||
        !arg_u64(L, 3, "size", &size) ||
        !arg_u64(L, 4, "newProtect", &newProt))
        return 2;
    if (newProt > 0xFFFFFFFFull)
        return push_msg_fail(L, "newProtect out of range");
    if (!token_to_pid(L, token, "MemProtect", &pid))
        return 2;

    memset(&req, 0, sizeof(req));
    req.action = veilipc::kMemActionProtect;
    req.pid = pid;
    req.address = addr;
    req.size = size;
    req.protect = (uint32_t)newProt;
    rc = mem_call(L, &req, "MemProtect", &out);
    if (rc != 0)
        return rc;
    lua_pushinteger(L, (lua_Integer)out.old_protect);
    return 1;
}

static int l_memalloc(lua_State *L)
{
    uint64_t token = 0, size = 0, hint = 0;
    uint32_t pid = 0, protect = PAGE_READWRITE, method = 0, allocType = MEM_COMMIT | MEM_RESERVE;
    veilipc::MemoryIn req;
    veilipc::MemoryOut out;
    int rc;

    if (!arg_u64(L, 1, "token", &token) ||
        !arg_u64(L, 2, "size", &size))
        return 2;
    if (!opt_u32(L, 3, PAGE_READWRITE, "protect", &protect) ||
        !opt_u32(L, 4, 0, "method", &method) ||
        !opt_u32(L, 5, MEM_COMMIT | MEM_RESERVE, "allocType", &allocType) ||
        !opt_u64(L, 6, 0, "hint", &hint))
        return 2;
    if (!token_to_pid(L, token, "MemAlloc", &pid))
        return 2;

    memset(&req, 0, sizeof(req));
    req.action = veilipc::kMemActionAlloc;
    req.pid = pid;
    req.size = size;
    req.hint = hint;
    req.protect = protect;
    req.alloc_type = allocType;
    req.method = method;
    rc = mem_call(L, &req, "MemAlloc", &out);
    if (rc != 0)
        return rc;

    lua_createtable(L, 0, 4);
    set_u64f(L, "address", out.address);
    set_u64f(L, "regionSize", out.region_size);
    set_int(L, "method", (lua_Integer)out.method);
    set_int(L, "slot", (lua_Integer)out.slot);
    return 1;
}

static int l_memfree(lua_State *L)
{
    uint64_t token = 0, addr = 0, size = 0, freeType = MEM_RELEASE;
    uint32_t pid = 0;
    veilipc::MemoryIn req;
    veilipc::MemoryOut out;
    int rc;

    if (!arg_u64(L, 1, "token", &token) ||
        !arg_u64(L, 2, "address", &addr))
        return 2;
    if (!opt_u64(L, 3, 0, "size", &size) ||
        !opt_u64(L, 4, MEM_RELEASE, "freeType", &freeType))
        return 2;
    if (freeType > 0xFFFFFFFFull)
        return push_msg_fail(L, "freeType out of range");
    if (!token_to_pid(L, token, "MemFree", &pid))
        return 2;

    memset(&req, 0, sizeof(req));
    req.action = veilipc::kMemActionFree;
    req.pid = pid;
    req.address = addr;
    req.size = size;
    req.free_type = (uint32_t)freeType;
    rc = mem_call(L, &req, "MemFree", &out);
    if (rc != 0)
        return rc;
    lua_pushboolean(L, 1);
    return 1;
}

static int l_mdlalloc(lua_State *L)
{
    uint64_t token = 0, size = 0, hint = 0;
    uint32_t pid = 0, protect = PAGE_READWRITE;
    veilipc::MemoryIn req;
    veilipc::MemoryOut out;
    int rc;

    if (!arg_u64(L, 1, "token", &token) ||
        !arg_u64(L, 2, "size", &size))
        return 2;
    if (!opt_u32(L, 3, PAGE_READWRITE, "protect", &protect) ||
        !opt_u64(L, 4, 0, "hint", &hint))
        return 2;
    if (!token_to_pid(L, token, "MdlAlloc", &pid))
        return 2;

    memset(&req, 0, sizeof(req));
    req.action = veilipc::kMemActionMdlAlloc;
    req.pid = pid;
    req.size = size;
    req.hint = hint;
    req.protect = protect;
    rc = mem_call(L, &req, "MdlAlloc", &out);
    if (rc != 0)
        return rc;

    lua_createtable(L, 0, 4);
    set_u64f(L, "address", out.address);
    set_u64f(L, "regionSize", out.region_size);
    set_int(L, "slot", (lua_Integer)out.slot);
    set_int(L, "method", (lua_Integer)out.method);
    return 1;
}

static int l_mdlfree(lua_State *L)
{
    uint64_t token = 0, addr = 0;
    uint32_t pid = 0, slot = 0xFFFFFFFFu;
    veilipc::MemoryIn req;
    veilipc::MemoryOut out;
    int rc;

    if (!arg_u64(L, 1, "token", &token))
        return 2;
    if (!opt_u32(L, 2, 0xFFFFFFFFu, "slot", &slot) ||
        !opt_u64(L, 3, 0, "address", &addr))
        return 2;
    if (!token_to_pid(L, token, "MdlFree", &pid))
        return 2;

    memset(&req, 0, sizeof(req));
    req.action = veilipc::kMemActionMdlFree;
    req.pid = pid;
    req.slot = slot;
    req.address = addr;
    rc = mem_call(L, &req, "MdlFree", &out);
    if (rc != 0)
        return rc;
    lua_pushboolean(L, 1);
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Handles / physical memory                                                 */
/* ------------------------------------------------------------------------- */
static int l_handlelist(lua_State *L)
{
    uint32_t owner = 0, target = 0, cap = 256;
    veilipc::HandleListIn req;
    std::vector<uint8_t> outbuf;
    veilipc::HandleListOut *summary;
    DWORD ret = 0;
    uint32_t i, count;

    if (!opt_u32(L, 1, 0, "ownerPid", &owner) ||
        !opt_u32(L, 2, 0, "targetPid", &target) ||
        !opt_u32(L, 3, 256, "capacity", &cap))
        return 2;
    if (cap == 0)
        cap = 1;
    if (cap > veilipc::kMaxSystemHandles)
        cap = veilipc::kMaxSystemHandles;

    memset(&req, 0, sizeof(req));
    req.owner_pid = owner;
    req.target_pid = target;
    req.capacity = cap;
    outbuf.assign(sizeof(veilipc::HandleListOut) +
                  (size_t)cap * sizeof(veilipc::SystemHandleEntry), 0);
    summary = reinterpret_cast<veilipc::HandleListOut *>(outbuf.data());
    if (!veil_ioctl(veilipc::kIoctlHandleList, &req, (DWORD)sizeof(req),
                    outbuf.data(), (DWORD)outbuf.size(), &ret))
        return push_fail(L, "IOCTL HandleList");
    if (ret < sizeof(veilipc::HandleListOut))
        return push_msg_fail(L, "IOCTL HandleList returned a short buffer");

    count = summary->count;
    if (count > cap)
        count = cap;

    lua_createtable(L, (int)count, 3);
    for (i = 0; i < count; i++)
    {
        const veilipc::SystemHandleEntry *e =
            reinterpret_cast<const veilipc::SystemHandleEntry *>(outbuf.data() + sizeof(veilipc::HandleListOut)) + i;
        lua_createtable(L, 0, 6);
        set_int(L, "pid", (lua_Integer)e->pid);
        set_int(L, "handle", (lua_Integer)e->handle);
        set_u64f(L, "object", e->object);
        set_int(L, "typeIndex", (lua_Integer)e->type_index);
        set_int(L, "grantedAccess", (lua_Integer)e->granted_access);
        set_str(L, "type", wchar_array_to_utf8(e->type_name, veilipc::kMaxObjectTypeChars, e->type_name_length).c_str());
        lua_rawseti(L, -2, (lua_Integer)(i + 1));
    }
    set_u64f(L, "total", summary->total);
    set_boolf(L, "truncated", summary->truncated != 0);
    return 1;
}

static int l_handleduplicate(lua_State *L)
{
    uint64_t srcPid = 0, handle = 0, access = 0, flags = 0;
    veilipc::HandleDuplicateIn req;
    veilipc::HandleDuplicateOut out;
    DWORD ret = 0;

    if (!arg_u64(L, 1, "sourcePid", &srcPid) ||
        !arg_u64(L, 2, "handle", &handle))
        return 2;
    if (!opt_u64(L, 3, 0, "desiredAccess", &access) ||
        !opt_u64(L, 4, 0, "flags", &flags))
        return 2;
    if (srcPid == 0 || srcPid > 0xFFFFFFFFull ||
        handle == 0 || handle > 0xFFFFFFFFull ||
        access > 0xFFFFFFFFull || flags > 0xFFFFFFFFull)
        return push_msg_fail(L, "HandleDuplicate: argument out of range");

    memset(&req, 0, sizeof(req));
    req.source_pid = (uint32_t)srcPid;
    req.source_handle = (uint32_t)handle;
    req.desired_access = (uint32_t)access;
    req.flags = (uint32_t)flags;
    memset(&out, 0, sizeof(out));
    if (!veil_ioctl(veilipc::kIoctlHandleDuplicate, &req, (DWORD)sizeof(req),
                    &out, (DWORD)sizeof(out), &ret))
        return push_fail(L, "IOCTL HandleDuplicate");
    if (ret < sizeof(out))
        return push_msg_fail(L, "IOCTL HandleDuplicate returned a short buffer");
    lua_pushinteger(L, (lua_Integer)out.handle);
    return 1;
}

static int l_readphysical(lua_State *L)
{
    uint64_t addr = 0, size = 0;
    std::string data;

    if (!arg_u64(L, 1, "physicalAddress", &addr) ||
        !arg_u64(L, 2, "size", &size))
        return 2;
    if (size == 0 || size > (uint64_t)EVODRV_MAX_IMAGE_BYTES)
        return push_msg_fail(L, "size must be between 1 and 67108864 bytes");
    if (addr + size < addr)
        return push_msg_fail(L, "physical address range overflow");

    {
        uint64_t off = 0;
        while (off < size)
        {
            uint32_t chunk = (uint32_t)((size - off) > EVODRV_MAX_RW_SIZE ? EVODRV_MAX_RW_SIZE : (size - off));
            veilipc::PhysicalReadIn req;
            std::vector<uint8_t> outbuf(chunk, 0);
            DWORD ret = 0;

            memset(&req, 0, sizeof(req));
            req.physical_address = addr + off;
            req.size = chunk;
            if (!veil_ioctl(veilipc::kIoctlReadPhysical, &req, (DWORD)sizeof(req),
                            outbuf.data(), (DWORD)outbuf.size(), &ret))
                return push_fail(L, "IOCTL ReadPhysical");
            if (ret != chunk)
            {
                char msg[160];
                _snprintf(msg, sizeof(msg) - 1, "short physical read: got %lu of %lu bytes at 0x%llX",
                          (unsigned long)ret, (unsigned long)chunk,
                          (unsigned long long)(addr + off));
                msg[sizeof(msg) - 1] = 0;
                return push_msg_fail(L, msg);
            }
            data.append(reinterpret_cast<const char *>(outbuf.data()), chunk);
            off += chunk;
        }
    }
    lua_pushlstring(L, data.data(), data.size());
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Injection (InjectPath 0x00222078 + ImageBegin/Chunk/Commit/Abort)          */
/* ------------------------------------------------------------------------- */
static int l_injectpath(lua_State *L)
{
    uint32_t pidArg = 0;
    uint64_t modeArg = veilipc::kInjectModeKernelMap;
    uint64_t allocArg = 0, flagsArg = 0;
    const char *path;
    std::wstring wpath;
    veilipc::FnInjectPathIn req;
    veilipc::FnInjectOut out;
    DWORD ret = 0;

    if (!arg_pid(L, 1, "pid", &pidArg))
        return 2;
    if (lua_type(L, 2) != LUA_TSTRING)
        return push_msg_fail(L, "argument 'path' must be a string");
    path = lua_tolstring(L, 2, NULL);
    if (!opt_u64(L, 3, veilipc::kInjectModeKernelMap, "mode", &modeArg) ||
        !opt_u64(L, 4, 0, "alloc", &allocArg) ||
        !opt_u64(L, 5, 0, "flags", &flagsArg))
        return 2;
    if (modeArg > 0xFFFFFFFFull || allocArg > 0xFFFFFFFFull || flagsArg > 0xFFFFFFFFull)
        return push_msg_fail(L, "InjectPath: argument out of range");
    if (!utf8_to_wide(path, &wpath))
        return push_msg_fail(L, "path is not valid UTF-8");
    if (wpath.empty() || wpath.size() >= veilipc::kMaxInjectPathChars)
        return push_msg_fail(L, "path length must be 1..259 UTF-16 chars");

    memset(&req, 0, sizeof(req));
    req.pid = (uint32_t)pidArg;
    req.mode = (uint32_t)modeArg;
    req.alloc = (uint32_t)allocArg;
    req.flags = (uint32_t)flagsArg;
    memcpy(req.path, wpath.data(), wpath.size() * sizeof(wchar_t));
    memset(&out, 0, sizeof(out));
    if (!veil_ioctl(veilipc::kIoctlInjectPath, &req, (DWORD)sizeof(req),
                    &out, (DWORD)sizeof(out), &ret))
        return push_fail(L, "IOCTL InjectPath");
    if (ret < sizeof(out))
        return push_msg_fail(L, "IOCTL InjectPath returned a short buffer");

    push_inject_result(L, &out);
    return 1;
}

static int l_injectbuffer(lua_State *L)
{
    uint32_t pidArg = 0;
    uint64_t modeArg = veilipc::kInjectModeKernelMap;
    uint64_t allocArg = 0, flagsArg = 0;
    const char *data;
    size_t len = 0;
    veilipc::ImageBeginIn begin;
    veilipc::ImageBeginOut beginOut;
    DWORD ret = 0;
    uint32_t token, maxChunk;
    size_t off = 0;

    if (!arg_pid(L, 1, "pid", &pidArg))
        return 2;
    if (lua_type(L, 2) != LUA_TSTRING)
        return push_msg_fail(L, "argument 'data' must be a string of bytes");
    data = lua_tolstring(L, 2, &len);
    if (!opt_u64(L, 3, veilipc::kInjectModeKernelMap, "mode", &modeArg) ||
        !opt_u64(L, 4, 0, "alloc", &allocArg) ||
        !opt_u64(L, 5, 0, "flags", &flagsArg))
        return 2;
    if (modeArg > 0xFFFFFFFFull || allocArg > 0xFFFFFFFFull || flagsArg > 0xFFFFFFFFull)
        return push_msg_fail(L, "InjectBuffer: argument out of range");
    if (len < 0x40 || len > (size_t)EVODRV_MAX_IMAGE_BYTES)
        return push_msg_fail(L, "image length must be between 64 and 67108864 bytes");

    memset(&begin, 0, sizeof(begin));
    begin.pid = (uint32_t)pidArg;
    begin.size = (uint32_t)len;
    begin.mode = (uint32_t)modeArg;
    begin.alloc = (uint32_t)allocArg;
    begin.flags = (uint32_t)flagsArg;
    memset(&beginOut, 0, sizeof(beginOut));
    if (!veil_ioctl(veilipc::kIoctlImageBegin, &begin, (DWORD)sizeof(begin),
                    &beginOut, (DWORD)sizeof(beginOut), &ret))
        return push_fail(L, "IOCTL ImageBegin");
    if (ret < sizeof(beginOut))
        return push_msg_fail(L, "IOCTL ImageBegin returned a short buffer");
    if (beginOut.status != 0)
        return push_ntfail(L, "ImageBegin", (uint32_t)beginOut.status);
    token = beginOut.token;
    if (token == 0)
        return push_msg_fail(L, "IOCTL ImageBegin returned token 0");

    maxChunk = beginOut.max_chunk;
    if (maxChunk == 0 || maxChunk > EVODRV_MAX_IMAGE_CHUNK)
        maxChunk = EVODRV_MAX_IMAGE_CHUNK;

    while (off < len)
    {
        uint32_t chunk = (uint32_t)((len - off) > maxChunk ? maxChunk : (len - off));
        std::vector<uint8_t> inbuf(sizeof(veilipc::ImageChunkIn) + chunk, 0);
        veilipc::ImageChunkIn *chunkReq = reinterpret_cast<veilipc::ImageChunkIn *>(inbuf.data());
        DWORD chunkRet = 0;

        chunkReq->token = token;
        chunkReq->offset = (uint32_t)off;
        chunkReq->size = chunk;
        memcpy(inbuf.data() + sizeof(veilipc::ImageChunkIn), data + off, chunk);
        if (!veil_ioctl(veilipc::kIoctlImageChunk, inbuf.data(), (DWORD)inbuf.size(),
                        NULL, 0, &chunkRet))
        {
            DWORD err = GetLastError();
            uint32_t abortToken = token;
            DWORD dummy = 0;
            veil_ioctl(veilipc::kIoctlImageAbort, &abortToken, (DWORD)sizeof(abortToken),
                       NULL, 0, &dummy);
            SetLastError(err);
            return push_fail(L, "IOCTL ImageChunk");
        }
        off += chunk;
    }

    {
        veilipc::ImageCommitIn commit;
        veilipc::FnInjectOut out;
        DWORD commitRet = 0;

        memset(&commit, 0, sizeof(commit));
        commit.token = token;
        commit.pid = (uint32_t)pidArg;
        commit.mode = (uint32_t)modeArg;
        commit.alloc = (uint32_t)allocArg;
        commit.flags = (uint32_t)flagsArg;
        memset(&out, 0, sizeof(out));
        if (!veil_ioctl(veilipc::kIoctlImageCommit, &commit, (DWORD)sizeof(commit),
                        &out, (DWORD)sizeof(out), &commitRet))
            return push_fail(L, "IOCTL ImageCommit");
        if (commitRet < sizeof(out))
            return push_msg_fail(L, "IOCTL ImageCommit returned a short buffer");
        push_inject_result(L, &out);
        return 1;
    }
}

/* ------------------------------------------------------------------------- */
/* Protect / Unprotect (mapped onto ProcessHide + ProtectionPolicy)          */
/* ------------------------------------------------------------------------- */
static BOOL process_hide_call(uint32_t action, uint32_t pid, uint32_t flags,
                              uint32_t denyAccess, int32_t *outStatus)
{
    veilipc::ProcessHideIn req;
    veilipc::ProcessHideOut out;
    DWORD ret = 0;

    memset(&req, 0, sizeof(req));
    req.action = action;
    req.pid = pid;
    req.flags = flags;
    req.deny_access = denyAccess;
    memset(&out, 0, sizeof(out));
    if (!veil_ioctl(veilipc::kIoctlProcessHide, &req, (DWORD)sizeof(req),
                    &out, (DWORD)sizeof(out), &ret))
        return FALSE;
    if (outStatus)
        *outStatus = out.status;
    return TRUE;
}

static BOOL protection_policy_call(uint32_t action, uint32_t pid, uint32_t denyAccess)
{
    veilipc::ProtectionPolicyIn req;
    veilipc::ProtectionPolicyOut out;
    DWORD ret = 0;

    memset(&req, 0, sizeof(req));
    req.action = action;
    req.pid = pid;
    req.deny_access = denyAccess;
    memset(&out, 0, sizeof(out));
    return veil_ioctl(veilipc::kIoctlProtectionPolicy, &req, (DWORD)sizeof(req),
                      &out, (DWORD)sizeof(out), &ret);
}

static int l_protect(lua_State *L)
{
    uint64_t token = 0, param = 0;
    uint32_t pid = 0, flags = 0;

    if (!arg_u64(L, 1, "token", &token))
        return 2;
    if (lua_gettop(L) < 2 || lua_type(L, 2) == LUA_TNONE || lua_type(L, 2) == LUA_TNIL)
        return push_msg_fail(L, "missing protect flags");
    if (!parse_protect_flags(L, 2, &flags))
        return 2;
    if (!opt_u64(L, 3, 0, "param", &param))
        return 2;
    if (flags == 0)
        return push_msg_fail(L, "protect flags must not be 0");
    if (!token_to_pid(L, token, "Protect", &pid))
        return 2;

    if (flags & (EVODRV_PROTECT_HIDE_PROCESS | EVODRV_PROTECT_BLOCK_DEBUGGER | EVODRV_PROTECT_ANTI_ATTACH))
    {
        uint32_t hideFlags = (flags & EVODRV_PROTECT_HIDE_PROCESS)
                                 ? veilipc::kProcHideFlagList
                                 : veilipc::kProcHideFlagHandles;
        int32_t st = 0;
        if (!process_hide_call(veilipc::kProcHideActionAdd, pid, hideFlags, 0, &st))
            return push_fail(L, "IOCTL ProcessHide(Add)");
        if (st != 0)
            return push_ntfail(L, "ProcessHide(Add)", (uint32_t)st);
    }
    if ((flags & EVODRV_PROTECT_PROTECT_MEMORY) &&
        !(flags & (EVODRV_PROTECT_HIDE_PROCESS | EVODRV_PROTECT_BLOCK_DEBUGGER | EVODRV_PROTECT_ANTI_ATTACH)))
    {
        if (!protection_policy_call(veilipc::kProtectionActionAdd, pid, EVODRV_MEM_GUARD_DENY_MASK))
            return push_fail(L, "IOCTL ProtectionPolicy(Add)");
    }
    if (flags & EVODRV_PROTECT_HIDE_CE)
    {
        uint32_t cePid = (uint32_t)GetCurrentProcessId();
        int32_t st = 0;
        if (!process_hide_call(veilipc::kProcHideActionAdd, cePid, veilipc::kProcHideFlagList, 0, &st))
            return push_fail(L, "IOCTL ProcessHide(Add CE)");
        if (st != 0)
            return push_ntfail(L, "ProcessHide(Add CE)", (uint32_t)st);
        g_hide_ce = 1;
    }
    (void)param;
    lua_pushboolean(L, 1);
    return 1;
}

static int l_unprotect(lua_State *L)
{
    uint64_t token = 0, param = 0;
    uint32_t pid = 0, flags = 0;

    if (!arg_u64(L, 1, "token", &token))
        return 2;
    if (!opt_u32(L, 2, 0, "flags", &flags))
        return 2;
    if (!opt_u64(L, 3, 0, "param", &param))
        return 2;
    if (!token_to_pid(L, token, "Unprotect", &pid))
        return 2;

    {
        int32_t st = 0;
        if (!process_hide_call(veilipc::kProcHideActionSub, pid, 0, 0, &st))
            return push_fail(L, "IOCTL ProcessHide(Sub)");
        /* st == STATUS_NOT_FOUND is fine: nothing was hidden/protected. */
    }
    if (!protection_policy_call(veilipc::kProtectionActionRemove, pid, 0))
        return push_fail(L, "IOCTL ProtectionPolicy(Remove)");

    if (g_hide_ce && (flags == 0 || (flags & EVODRV_PROTECT_HIDE_CE)))
    {
        int32_t st = 0;
        uint32_t cePid = (uint32_t)GetCurrentProcessId();
        if (process_hide_call(veilipc::kProcHideActionSub, cePid, 0, 0, &st))
            g_hide_ce = 0;
    }
    (void)param;
    lua_pushboolean(L, 1);
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Raw DeviceIoControl escape hatch                                          */
/* ------------------------------------------------------------------------- */
static int l_ioctl(lua_State *L)
{
    uint64_t code = 0, outsize = 4096;
    const char *inbuf = NULL;
    size_t insize = 0;
    void *out = NULL;
    DWORD ret = 0;

    if (!arg_u64(L, 1, "code", &code))
        return 2;
    if (code > 0xFFFFFFFFull)
        return push_msg_fail(L, "ioctl code out of range");
    if (lua_gettop(L) >= 2 && lua_type(L, 2) != LUA_TNONE && lua_type(L, 2) != LUA_TNIL)
    {
        if (lua_type(L, 2) != LUA_TSTRING)
            return push_msg_fail(L, "argument 'inbuf' must be a string or nil");
        inbuf = lua_tolstring(L, 2, &insize);
    }
    if (lua_gettop(L) >= 3 && lua_type(L, 3) != LUA_TNONE && lua_type(L, 3) != LUA_TNIL)
    {
        if (!arg_u64(L, 3, "outsize", &outsize))
            return 2;
    }
    if (outsize == 0 || outsize > EVODRV_MAX_RAW_OUT_SIZE)
        return push_msg_fail(L, "outsize out of range");

    out = malloc((size_t)outsize);
    if (!out)
        return push_msg_fail(L, "out of memory");

    if (!veil_ioctl((DWORD)code, inbuf, (DWORD)insize, out, (DWORD)outsize, &ret))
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
    g_attached_pid = 0;
    g_hide_ce = 0;
    g_device_path.clear();

    L = ef->GetLuaState();
    if (!L)
        return FALSE;

    /* Legacy DRAFT entry points - kept with the same names and argument shape. */
    lua_register(L, "evoDrvConnect",          l_connect);
    lua_register(L, "evoDrvDisconnect",       l_disconnect);
    lua_register(L, "evoDrvIsConnected",      l_isconnected);
    lua_register(L, "evoDrvGetVersion",       l_getversion);
    lua_register(L, "evoDrvOpenProcess",      l_openprocess);
    lua_register(L, "evoDrvCloseProcess",     l_closeprocess);
    lua_register(L, "evoDrvReadMemory",       l_readmemory);
    lua_register(L, "evoDrvWriteMemory",      l_writememory);
    lua_register(L, "evoDrvQueryRegion",      l_queryregion);
    lua_register(L, "evoDrvGetModule",        l_getmodule);
    lua_register(L, "evoDrvProtect",          l_protect);
    lua_register(L, "evoDrvUnprotect",        l_unprotect);
    lua_register(L, "evoDrvIoctl",            l_ioctl);

    /* Process attach / thread debugging. */
    lua_register(L, "evoDrvQueryProcess",     l_queryprocess);
    lua_register(L, "evoDrvProcessInfo",      l_processinfo);
    lua_register(L, "evoDrvEnumThreads",      l_enumthreads);
    lua_register(L, "evoDrvSuspendThread",    l_suspendthread);
    lua_register(L, "evoDrvResumeThread",     l_resumethread);
    lua_register(L, "evoDrvGetContext",       l_getcontext);
    lua_register(L, "evoDrvSetContext",       l_setcontext);

    /* Memory / regions / modules. */
    lua_register(L, "evoDrvQueryRegions",     l_queryregions);
    lua_register(L, "evoDrvMemProtect",       l_memprotect);
    lua_register(L, "evoDrvMemAlloc",         l_memalloc);
    lua_register(L, "evoDrvMemFree",          l_memfree);
    lua_register(L, "evoDrvMdlAlloc",         l_mdlalloc);
    lua_register(L, "evoDrvMdlFree",          l_mdlfree);
    lua_register(L, "evoDrvModuleList",       l_modulelist);
    lua_register(L, "evoDrvModuleInfo",       l_moduleinfo);
    lua_register(L, "evoDrvSystemModules",    l_systemmodules);

    /* Injection / handles / physical. */
    lua_register(L, "evoDrvInjectPath",       l_injectpath);
    lua_register(L, "evoDrvInjectBuffer",     l_injectbuffer);
    lua_register(L, "evoDrvHandleList",       l_handlelist);
    lua_register(L, "evoDrvHandleDuplicate",  l_handleduplicate);
    lua_register(L, "evoDrvReadPhysical",     l_readphysical);

    return TRUE;
}

BOOL __stdcall CEPlugin_DisablePlugin(void)
{
    if (g_hide_ce && device_is_open())
    {
        int32_t st = 0;
        process_hide_call(veilipc::kProcHideActionSub, (uint32_t)GetCurrentProcessId(), 0, 0, &st);
        g_hide_ce = 0;
    }
    if (device_is_open())
    {
        CloseHandle(g_device);
        g_device = INVALID_HANDLE_VALUE;
    }
    g_attached_pid = 0;
    g_device_path.clear();
    return TRUE;
}