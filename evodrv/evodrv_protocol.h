/*
 * evodrv_protocol.h - EvoDrv CE bridge <-> Veil kernel driver contract
 * ============================================================================
 * The old DRAFT v1.0 placeholder protocol (\\.\EvoDrv, device type 0x8333,
 * IOCTL 0x8333080x) is gone.  The bridge now speaks the real Veil driver
 * protocol (driver_base 2.2.0):
 *
 *   - device            : \Device\VeilDev_<8 hex>, link \\.\VeilDev_<8 hex>
 *                         (random per load; read from
 *                         HKLM\SYSTEM\CurrentControlSet\Services\Veil\Parameters
 *                         value "DeviceLink", with QueryDosDevice fallback)
 *   - IOCTL code family : CTL_CODE(FILE_DEVICE_UNKNOWN, 0x800 + fn,
 *                         METHOD_BUFFERED, FILE_ANY_ACCESS) = 0x00222xxx
 *   - channels          : IOCTL (preferred) or SHM doorbell (optional; see
 *                         veil_protocol/shm.h and kIoctlShmAttach/Call/Detach)
 *   - access            : device SDDL is SYSTEM + Administrators only; CE must
 *                         run elevated.  CreateFileW(GENERIC_READ|WRITE).
 *
 * The wire structs / constants live verbatim in veil_protocol/protocol.h,
 * synced from D:\project\driver_base\protocol by ci/sync_veil_protocol.ps1.
 * This header only adds bridge-level aliases (legacy EVODRV_* names, protect
 * flag bits, capability bits, paths and size limits).
 * ============================================================================
 */

#ifndef EVODRV_PROTOCOL_H
#define EVODRV_PROTOCOL_H

#include "veil_protocol/protocol.h"

/* ------------------------------------------------------------------------- */
/* Bridge / driver identity                                                  */
/* ------------------------------------------------------------------------- */
#define EVODRV_BRIDGE_VERSION_MAJOR 2u
#define EVODRV_BRIDGE_VERSION_MINOR 0u
#define EVODRV_BRIDGE_VERSION       ((EVODRV_BRIDGE_VERSION_MAJOR << 16) | EVODRV_BRIDGE_VERSION_MINOR)

#define EVODRV_SERVICE_NAME_W       L"Veil"
#define EVODRV_REG_PARAMETERS_PATH  L"SYSTEM\\CurrentControlSet\\Services\\Veil\\Parameters"
#define EVODRV_REG_SERVICE_PATH     L"SYSTEM\\CurrentControlSet\\Services\\Veil"
#define EVODRV_DEVICE_LINK_VALUE    L"DeviceLink"
#define EVODRV_DEVICE_STEM          L"VeilDev_"
#define EVODRV_PROTOCOL_VERSION     0x00020000u  /* Veil 2.2.0 (no version IOCTL) */

/* ------------------------------------------------------------------------- */
/* Limits (mirrors the driver)                                               */
/* ------------------------------------------------------------------------- */
#define EVODRV_MAX_RW_SIZE          (veilipc::kMaxTransferSize)   /* 4 MiB per IOCTL */
#define EVODRV_MAX_IMAGE_BYTES      (veilipc::kMaxImageBytes)     /* 64 MiB */
#define EVODRV_MAX_IMAGE_CHUNK      (veilipc::kMaxImageChunk)     /* 3 MiB */
#define EVODRV_MAX_RAW_OUT_SIZE     (16u * 1024u * 1024u)

/* ------------------------------------------------------------------------- */
/* Version / capability bits returned by evoDrvGetVersion()                  */
/* Veil has no GET_VERSION IOCTL, so the plugin synthesises this table from  */
/* the compiled protocol generation.  The first bits keep the old meanings.  */
/* ------------------------------------------------------------------------- */
#define EVODRV_CAP_READ             0x00000001u
#define EVODRV_CAP_WRITE            0x00000002u
#define EVODRV_CAP_QUERY_REGION     0x00000004u
#define EVODRV_CAP_ENUM_MODULES     0x00000008u
#define EVODRV_CAP_PROTECT          0x00000010u
#define EVODRV_CAP_HIDE             0x00000020u
#define EVODRV_CAP_ANTI_ATTACH      0x00000040u
#define EVODRV_CAP_ATTACH           0x00000080u  /* ProcessAttach 0x0022204C       */
#define EVODRV_CAP_THREADS          0x00000100u  /* enumerate/suspend/resume       */
#define EVODRV_CAP_CONTEXT          0x00000200u  /* get/set GPR + DR (x64)         */
#define EVODRV_CAP_MEMORY           0x00000400u  /* protect/alloc/free/mdl         */
#define EVODRV_CAP_INJECT           0x00000800u  /* InjectPath + ImageBegin..Abort */
#define EVODRV_CAP_PHYSICAL         0x00001000u  /* ReadPhysical                   */
#define EVODRV_CAP_HANDLES          0x00002000u  /* HandleList / HandleDuplicate   */
#define EVODRV_CAP_SYSTEM_MODULES   0x00004000u  /* SystemModules                  */
#define EVODRV_CAP_ALL              0x00007FFFu

/* ------------------------------------------------------------------------- */
/* Protect flags (bridge-level).  Veil has no single PROTECT IOCTL; the      */
/* plugin maps these bits onto ProcessHide (10) / ProtectionPolicy (18):     */
/*   hide_process  -> ProcessHide Add flags=List   (unlinks ActiveProcessLinks) */
/*   block_debugger, anti_attach -> ProcessHide Add flags=Handles (default   */
/*                    deny mask strips VM_READ/WRITE/CREATE_THREAD/... )      */
/*   protect_memory -> ProtectionPolicy Add deny=CREATE_THREAD|VM_OPERATION|  */
/*                     VM_WRITE                                                */
/*   hide_ce       -> ProcessHide Add flags=List on the CE process (hides CE */
/*                    from system process enumeration while active)           */
/* ------------------------------------------------------------------------- */
#define EVODRV_PROTECT_HIDE_PROCESS     0x00000001u
#define EVODRV_PROTECT_BLOCK_DEBUGGER   0x00000002u
#define EVODRV_PROTECT_HIDE_CE          0x00000004u
#define EVODRV_PROTECT_ANTI_ATTACH      0x00000008u
#define EVODRV_PROTECT_PROTECT_MEMORY   0x00000010u
#define EVODRV_PROTECT_ALL             (EVODRV_PROTECT_HIDE_PROCESS | EVODRV_PROTECT_BLOCK_DEBUGGER | \
                                        EVODRV_PROTECT_HIDE_CE | EVODRV_PROTECT_ANTI_ATTACH | \
                                        EVODRV_PROTECT_PROTECT_MEMORY)

/* Deny mask used by the protect_memory mapping (VM_OPERATION | VM_WRITE). */
#define EVODRV_MEM_GUARD_DENY_MASK      (0x0008u | 0x0020u)

#endif /* EVODRV_PROTOCOL_H */