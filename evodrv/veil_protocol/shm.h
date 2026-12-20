// driver_base - v58: MDL 共享内存通道（用户态 <-> 驱动）。
//
// 背景：原来每条命令都是一次 DeviceIoControl(METHOD_BUFFERED)。I/O 管理器要为
// 每次调用分配一块 SystemBuffer、在用户/内核之间来回拷一次、再走一遍 IRP 派发。
// 高频小读写（读 16 字节、写 8 字节）的时间大头全在这套搬运上，不在真正干活的那几行。
//
// 现在改成：句柄打开后调一次 kIoctlShmAttach，驱动分配一块非分页内存、建 MDL、
// 把它映射进调用方进程；之后所有命令都写进这块内存，再用 kIoctlShmCall 敲一下门铃
// （不带任何缓冲区）。驱动会把请求头与输入复制到内核私有快照，再校验和执行，
// 避免用户线程在校验之后改写请求；不再由 I/O 管理器复制整块共享区。
//
// 布局：
//   [ Header (128B) ][ in 区 ][ out 区 ]
//   in/out 区大小由驱动 attach 时算好，写回 header；请求字段也放在 header 里，
//   所以门铃本身不需要参数。
//
// 这套结构两侧共用，字段顺序/大小一旦定下就不能改（lib 与驱动同代交付）。
#pragma once

#include "types.h"

namespace veilipc {
namespace shm {

// 'VSHM'
inline constexpr uint32_t kMagic = 0x4D485356u;
// 0x0001_0000 -> 1.0
inline constexpr uint32_t kVersion = 0x00010000u;

inline constexpr uint32_t kHeaderBytes = 128u;
inline constexpr uint32_t kDefaultBytes = 2u << 20;   // 2 MiB（out 区约 1 MiB）
inline constexpr uint32_t kMinBytes = 64u << 10;      // 64 KiB
inline constexpr uint32_t kMaxBytes = 8u << 20;       // 8 MiB

// header.state
inline constexpr uint32_t kStateIdle = 0;
inline constexpr uint32_t kStatePosted = 1;   // 客户端写好请求、已敲门铃
inline constexpr uint32_t kStateDone = 2;     // 驱动处理完

// attach 的 flags
inline constexpr uint32_t kAttachFlagNone = 0;

struct Header {
    uint32_t magic;         // kMagic
    uint32_t version;       // kVersion
    uint32_t capacity;      // 整块大小（含 header）
    uint32_t in_offset;     // 输入区相对基址的偏移
    uint32_t in_capacity;   // 输入区容量
    uint32_t out_offset;
    uint32_t out_capacity;
    uint32_t attach_pid;    // 建立映射的进程；别的进程敲门铃一律拒

    // ---- 请求/应答（每次调用重写）----
    volatile uint32_t seq;      // 客户端自增；驱动回写 ack = seq
    volatile uint32_t ack;      // 驱动处理完后 = seq
    volatile uint32_t state;    // kState*
    volatile int32_t status;    // 驱动的 NTSTATUS
    volatile uint32_t info;     // 等价于 DeviceIoControl 的 lpBytesReturned
    uint32_t code;              // 沿用 protocol.h 里的 kIoctl* 编号
    uint32_t in_size;
    uint32_t out_size;

    uint32_t reserved[16];     // 补到 128 字节
};

struct AttachIn {
    uint32_t size;    // 0 = 按 kDefaultBytes；会用 kMin/kMaxBytes 夹一下
    uint32_t flags;
};

struct AttachOut {
    uint64_t user_va;      // 映射到调用方进程的基址
    uint32_t size;         // 实际大小
    uint32_t in_offset;
    uint32_t in_capacity;
    uint32_t out_offset;
    uint32_t out_capacity;
    uint32_t reserved;
};

static_assert(sizeof(Header) == kHeaderBytes, "shm::Header 必须正好 128 字节");

}  // namespace shm
}  // namespace veilipc
