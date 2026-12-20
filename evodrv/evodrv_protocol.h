/*
 * evodrv_protocol.h - EvoDrv device protocol (DRAFT v1.0)
 * ============================================================================
 * Shared contract between:
 *   - the EvoDrv kernel driver (written by the user), and
 *   - the Cheat Engine side (evodrv plugin DLL + autorun Lua script).
 *
 * Everything in this file is a PLACEHOLDER protocol definition.  When the
 * real driver interface document is available, only this header (and, if the
 * driver needs different framing, evodrv/evodrv_plugin.c) has to be updated;
 * the Lua layer and the CI pipeline stay untouched.
 *
 * Conventions
 *   - All multi-byte integer fields are little-endian (native on x86/x64).
 *   - All IOCTLs use METHOD_BUFFERED and FILE_ANY_ACCESS.
 *   - Structs are laid out so that no implicit padding is required: 8-byte
 *     fields come first, then 4-byte fields, then arrays.  Sizes are checked
 *     at compile time below.
 *   - Strings are UTF-16 code units stored in evo_u16[] arrays, NUL terminated.
 *   - A "token" is an opaque driver-generated handle that identifies an opened
 *     target process.  Token 0 is always invalid.  The driver is free to pick
 *     the token value; keeping it a small non-zero integer (e.g. a handle
 *     index) makes it friendlier to Lua.
 * ============================================================================
 */

#ifndef EVODRV_PROTOCOL_H
#define EVODRV_PROTOCOL_H

/* ------------------------------------------------------------------------- */
/* Basic types (kept independent from WDK / mingw / MSVC headers)            */
/* ------------------------------------------------------------------------- */
typedef unsigned char      evo_u8;
typedef unsigned short     evo_u16;
typedef unsigned int       evo_u32;
typedef unsigned long long evo_u64;

#if defined(__cplusplus)
#  define EVODRV_CHECK(cond, msg) static_assert(cond, msg)
#elif (defined(_MSC_VER) && _MSC_VER >= 1920) || (defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L)
#  define EVODRV_CHECK(cond, msg) _Static_assert(cond, msg)
#else
#  define EVODRV_CHECK(cond, msg)
#endif

/* ------------------------------------------------------------------------- */
/* Device identity                                                           */
/* ------------------------------------------------------------------------- */
/* Device type 0x8333 lives in the "custom range" (0x8000-0xFFFF) so it does
 * not collide with FILE_DEVICE_UNKNOWN based drivers.                       */
#define EVODRV_DEVICE_TYPE          0x8333u

#define EVODRV_DEVICE_NAME_A        "\\\\.\\EvoDrv"      /* user mode path   */
#define EVODRV_DEVICE_NAME_W        L"\\\\.\\EvoDrv"     /* user mode path   */
#define EVODRV_KERNEL_DEVICE_NAME   L"\\Device\\EvoDrv"  /* IoCreateDevice   */
#define EVODRV_DOS_DEVICE_NAME      L"\\DosDevices\\EvoDrv" /* symbolic link */

/* ------------------------------------------------------------------------- */
/* Protocol version / capabilities                                           */
/* ------------------------------------------------------------------------- */
#define EVODRV_PROTOCOL_MAJOR       1u
#define EVODRV_PROTOCOL_MINOR       0u
#define EVODRV_PROTOCOL_VERSION     ((EVODRV_PROTOCOL_MAJOR << 16) | EVODRV_PROTOCOL_MINOR)

/* EVODRV_VERSION_INFO.capabilities bit mask                                 */
#define EVODRV_CAP_READ             0x00000001u /* READ_MEMORY supported          */
#define EVODRV_CAP_WRITE            0x00000002u /* WRITE_MEMORY supported         */
#define EVODRV_CAP_QUERY_REGION     0x00000004u /* QUERY_REGION supported         */
#define EVODRV_CAP_ENUM_MODULES     0x00000008u /* ENUM_MODULES supported         */
#define EVODRV_CAP_PROTECT          0x00000010u /* PROTECT / UNPROTECT supported  */
#define EVODRV_CAP_HIDE             0x00000020u /* process hiding part of PROTECT */
#define EVODRV_CAP_ANTI_ATTACH      0x00000040u /* debugger blocking part of PROTECT */

/* ------------------------------------------------------------------------- */
/* Status codes (EVODRV_*_INFO.status / response structs)                    */
/* ------------------------------------------------------------------------- */
#define EVODRV_STATUS_OK                 0u
#define EVODRV_STATUS_ERROR              1u /* generic failure                    */
#define EVODRV_STATUS_NOT_SUPPORTED      2u
#define EVODRV_STATUS_INVALID_PARAMETER  3u
#define EVODRV_STATUS_NO_MORE_DATA       4u /* module enumeration reached the end */
#define EVODRV_STATUS_ACCESS_DENIED      5u
#define EVODRV_STATUS_PROCESS_NOT_FOUND  6u
#define EVODRV_STATUS_INVALID_TOKEN      7u
#define EVODRV_STATUS_PARTIAL_COPY       8u
#define EVODRV_STATUS_BUFFER_TOO_SMALL   9u
#define EVODRV_STATUS_TIMEOUT            10u

/* ------------------------------------------------------------------------- */
/* IOCTL numbers                                                             */
/* ------------------------------------------------------------------------- */
#ifndef CTL_CODE
#  define CTL_CODE(DeviceType, Function, Method, Access) \
     (((DeviceType) << 16) | ((Access) << 14) | ((Function) << 2) | (Method))
#endif
#ifndef FILE_ANY_ACCESS
#  define FILE_ANY_ACCESS 0
#endif
#ifndef METHOD_BUFFERED
#  define METHOD_BUFFERED 0
#endif

#define EVODRV_FN_GET_VERSION       0x800u
#define EVODRV_FN_OPEN_PROCESS      0x801u
#define EVODRV_FN_CLOSE_PROCESS     0x802u
#define EVODRV_FN_READ_MEMORY       0x803u
#define EVODRV_FN_WRITE_MEMORY      0x804u
#define EVODRV_FN_QUERY_REGION      0x805u
#define EVODRV_FN_ENUM_MODULES      0x806u
#define EVODRV_FN_PROTECT           0x807u
#define EVODRV_FN_UNPROTECT         0x808u

#define EVODRV_IOCTL(fn)            CTL_CODE(EVODRV_DEVICE_TYPE, (fn), METHOD_BUFFERED, FILE_ANY_ACCESS)

#define IOCTL_EVODRV_GET_VERSION    EVODRV_IOCTL(EVODRV_FN_GET_VERSION)
#define IOCTL_EVODRV_OPEN_PROCESS   EVODRV_IOCTL(EVODRV_FN_OPEN_PROCESS)
#define IOCTL_EVODRV_CLOSE_PROCESS  EVODRV_IOCTL(EVODRV_FN_CLOSE_PROCESS)
#define IOCTL_EVODRV_READ_MEMORY    EVODRV_IOCTL(EVODRV_FN_READ_MEMORY)
#define IOCTL_EVODRV_WRITE_MEMORY   EVODRV_IOCTL(EVODRV_FN_WRITE_MEMORY)
#define IOCTL_EVODRV_QUERY_REGION   EVODRV_IOCTL(EVODRV_FN_QUERY_REGION)
#define IOCTL_EVODRV_ENUM_MODULES   EVODRV_IOCTL(EVODRV_FN_ENUM_MODULES)
#define IOCTL_EVODRV_PROTECT        EVODRV_IOCTL(EVODRV_FN_PROTECT)
#define IOCTL_EVODRV_UNPROTECT      EVODRV_IOCTL(EVODRV_FN_UNPROTECT)

/* ------------------------------------------------------------------------- */
/* Structures                                                                */
/* ------------------------------------------------------------------------- */

/* IOCTL_EVODRV_GET_VERSION
 *   input : none
 *   output: EVODRV_VERSION_INFO                                          */
typedef struct _EVODRV_VERSION_INFO
{
    evo_u32 protocolVersion;  /* EVODRV_PROTOCOL_VERSION implemented by driver */
    evo_u32 driverVersion;    /* driver build number (driver defined)          */
    evo_u32 capabilities;     /* EVODRV_CAP_*                                  */
    evo_u32 flags;            /* reserved, must be 0                           */
    evo_u32 maxReadSize;      /* max bytes per READ_MEMORY (0 = 1 MiB default) */
    evo_u32 maxWriteSize;     /* max bytes per WRITE_MEMORY (0 = 1 MiB default)*/
    evo_u32 reserved[2];
} EVODRV_VERSION_INFO;
EVODRV_CHECK(sizeof(EVODRV_VERSION_INFO) == 32, "EVODRV_VERSION_INFO size");

/* Process access flags for EVODRV_OPEN_PROCESS_REQUEST.desiredAccess        */
#define EVODRV_PROCESS_ACCESS_READ   0x01u
#define EVODRV_PROCESS_ACCESS_WRITE  0x02u
#define EVODRV_PROCESS_ACCESS_ALL    0x03u

/* IOCTL_EVODRV_OPEN_PROCESS
 *   input : EVODRV_OPEN_PROCESS_REQUEST
 *   output: EVODRV_PROCESS_INFO                                          */
typedef struct _EVODRV_OPEN_PROCESS_REQUEST
{
    evo_u32 pid;
    evo_u32 desiredAccess;    /* EVODRV_PROCESS_ACCESS_*                       */
    evo_u32 flags;            /* reserved, must be 0                           */
    evo_u32 reserved;
} EVODRV_OPEN_PROCESS_REQUEST;
EVODRV_CHECK(sizeof(EVODRV_OPEN_PROCESS_REQUEST) == 16, "EVODRV_OPEN_PROCESS_REQUEST size");

typedef struct _EVODRV_PROCESS_INFO
{
    evo_u64 token;            /* opaque handle used by all later requests      */
    evo_u64 eprocess;         /* optional, 0 when not exposed                  */
    evo_u32 pid;
    evo_u32 status;           /* EVODRV_STATUS_*                               */
    evo_u64 reserved;
} EVODRV_PROCESS_INFO;
EVODRV_CHECK(sizeof(EVODRV_PROCESS_INFO) == 32, "EVODRV_PROCESS_INFO size");

/* IOCTL_EVODRV_CLOSE_PROCESS
 *   input : EVODRV_TOKEN_REQUEST   (only .token is used)
 *   output: none (NTSTATUS reports success)                              */
typedef struct _EVODRV_TOKEN_REQUEST
{
    evo_u64 token;
    evo_u64 reserved;
} EVODRV_TOKEN_REQUEST;
EVODRV_CHECK(sizeof(EVODRV_TOKEN_REQUEST) == 16, "EVODRV_TOKEN_REQUEST size");

/* IOCTL_EVODRV_READ_MEMORY
 *   input : EVODRV_READ_REQUEST
 *   output: raw bytes (exactly .size bytes on success)
 * The driver returns success only when the whole range could be read; on a
 * partial copy it should fail (STATUS_PARTIAL_COPY / EVODRV_STATUS_PARTIAL_COPY)
 * and the caller retries with a smaller size.                              */
typedef struct _EVODRV_READ_REQUEST
{
    evo_u64 token;
    evo_u64 address;
    evo_u32 size;
    evo_u32 flags;            /* reserved, must be 0                           */
} EVODRV_READ_REQUEST;
EVODRV_CHECK(sizeof(EVODRV_READ_REQUEST) == 24, "EVODRV_READ_REQUEST size");

/* IOCTL_EVODRV_WRITE_MEMORY
 *   input : EVODRV_WRITE_REQUEST header immediately followed by .size bytes
 *   output: none                                                         */
typedef struct _EVODRV_WRITE_REQUEST
{
    evo_u64 token;
    evo_u64 address;
    evo_u32 size;
    evo_u32 flags;            /* reserved, must be 0                           */
    /* evo_u8 data[size] follows the header in the input buffer            */
} EVODRV_WRITE_REQUEST;
EVODRV_CHECK(sizeof(EVODRV_WRITE_REQUEST) == 24, "EVODRV_WRITE_REQUEST size");

/* IOCTL_EVODRV_QUERY_REGION
 *   input : EVODRV_QUERY_REGION_REQUEST
 *   output: EVODRV_REGION_INFO                                           */
typedef struct _EVODRV_QUERY_REGION_REQUEST
{
    evo_u64 token;
    evo_u64 address;
    evo_u64 reserved;
} EVODRV_QUERY_REGION_REQUEST;
EVODRV_CHECK(sizeof(EVODRV_QUERY_REGION_REQUEST) == 24, "EVODRV_QUERY_REGION_REQUEST size");

typedef struct _EVODRV_REGION_INFO
{
    evo_u64 baseAddress;
    evo_u64 size;
    evo_u32 protection;       /* Win32 style: PAGE_READONLY, PAGE_READWRITE, ... */
    evo_u32 state;            /* Win32 style: MEM_COMMIT / MEM_RESERVE / MEM_FREE */
    evo_u32 regionType;       /* Win32 style: MEM_IMAGE / MEM_MAPPED / MEM_PRIVATE */
    evo_u32 status;           /* EVODRV_STATUS_*                                  */
} EVODRV_REGION_INFO;
EVODRV_CHECK(sizeof(EVODRV_REGION_INFO) == 32, "EVODRV_REGION_INFO size");

/* IOCTL_EVODRV_ENUM_MODULES
 *   input : EVODRV_MODULE_REQUEST (index is 0-based, in load order)
 *   output: EVODRV_MODULE_INFO
 * When index is out of range the driver returns EVODRV_STATUS_NO_MORE_DATA. */
#define EVODRV_MODULE_NAME_CHARS 260u

typedef struct _EVODRV_MODULE_REQUEST
{
    evo_u64 token;
    evo_u32 index;
    evo_u32 flags;            /* reserved, must be 0                           */
} EVODRV_MODULE_REQUEST;
EVODRV_CHECK(sizeof(EVODRV_MODULE_REQUEST) == 16, "EVODRV_MODULE_REQUEST size");

typedef struct _EVODRV_MODULE_INFO
{
    evo_u64 baseAddress;
    evo_u64 size;
    evo_u32 nameLength;       /* UTF-16 code units, excluding terminating NUL  */
    evo_u32 status;           /* EVODRV_STATUS_*                               */
    evo_u16 name[EVODRV_MODULE_NAME_CHARS]; /* full path, UTF-16, NUL terminated */
} EVODRV_MODULE_INFO;
EVODRV_CHECK(sizeof(EVODRV_MODULE_INFO) == 544, "EVODRV_MODULE_INFO size");

/* Debug protection ("调试保护") - DRAFT FLAGS
 * The final semantics of each bit will be defined by the driver interface
 * document.  Until then the CE side only forwards the bit mask.            */
#define EVODRV_PROTECT_HIDE_PROCESS     0x00000001u /* hide target from tools / debuggers  */
#define EVODRV_PROTECT_BLOCK_DEBUGGER   0x00000002u /* deny foreign debugger attach         */
#define EVODRV_PROTECT_HIDE_CE          0x00000004u /* hide CE process/modules from target  */
#define EVODRV_PROTECT_ANTI_ATTACH      0x00000008u /* harden debug object / PEB flags      */
#define EVODRV_PROTECT_PROTECT_MEMORY   0x00000010u /* block foreign writes to target memory*/

#define EVODRV_PROTECT_ALL             (EVODRV_PROTECT_HIDE_PROCESS | EVODRV_PROTECT_BLOCK_DEBUGGER | \
                                        EVODRV_PROTECT_HIDE_CE | EVODRV_PROTECT_ANTI_ATTACH | \
                                        EVODRV_PROTECT_PROTECT_MEMORY)

/* IOCTL_EVODRV_PROTECT / IOCTL_EVODRV_UNPROTECT
 *   input : EVODRV_PROTECT_REQUEST
 *   output: none
 * PROTECT   : apply the features selected in .flags (OR them together)
 * UNPROTECT : remove the features selected in .flags (0 = remove everything) */
typedef struct _EVODRV_PROTECT_REQUEST
{
    evo_u64 token;            /* token of the target process, or 0 if .pid is used */
    evo_u64 param;            /* driver defined extra parameter (0 = default)      */
    evo_u32 pid;              /* target pid when .token is 0                       */
    evo_u32 flags;            /* EVODRV_PROTECT_*                                  */
} EVODRV_PROTECT_REQUEST;
EVODRV_CHECK(sizeof(EVODRV_PROTECT_REQUEST) == 24, "EVODRV_PROTECT_REQUEST size");

#endif /* EVODRV_PROTOCOL_H */
