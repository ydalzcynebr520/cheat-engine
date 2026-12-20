// driver_base - shared IOCTL protocol between user mode and kernel mode.
// Included by both km/ and um/; keep it dependency-free apart from winioctl.h.
#pragma once

#include "types.h"
#include "shm.h"

#if !defined(VEIL_KM)
// CTL_CODE and the FILE_*/METHOD_* constants live in wdm.h for kernel builds;
// pulling <winioctl.h> there would drag the user-mode header into the driver.
#include <winioctl.h>
#endif

namespace veilipc {

// 协议只定义命令编号、请求/响应结构和标志。用户态与驱动同代交付，
// 每个 kIoctl* 按声明顺序连续编号，不保留旧编号，也不做版本协商。
// 一次请求最多移动 kMaxTransferSize 字节。

// 设备对象和符号链接由 driver_entry 在每次加载时生成随机后缀，
// 客户端从服务参数 DeviceLink 读回，不依赖固定设备名。
inline constexpr uint32_t kMaxTransferSize = 4u * 1024u * 1024u;

// 设备名前缀与注册表值名：前缀用于识别残留实例，后缀由驱动生成。
inline constexpr wchar_t kDeviceStem[] = L"VeilDev_";
inline constexpr wchar_t kDeviceLinkValue[] = L"DeviceLink";
// 注入路径最大字符数（含结尾 0）。
inline constexpr uint32_t kMaxInjectPathChars = 260;

inline constexpr uint32_t kDeviceType = FILE_DEVICE_UNKNOWN;

// 厂商自定义 IOCTL：功能号从 0x800 开始。
#define VEIL_CTL(fn) CTL_CODE(veilipc::kDeviceType, (0x800 + (fn)), METHOD_BUFFERED, FILE_ANY_ACCESS)

// ---------------------------------------------------------------------------
//  命令编号（v70 重整）
//
//  规则：
//    * 按功能族分段，段内留空位，新增能力不再挤进别人的区间；
//    * **同一族的多条命令合并成一条**，用请求结构里的 action / op 区分，
//      小差异用 flags 位表达（见各结构的注释）；
//    * 编号只增不改：已发布的号即使合并后废弃，也不复用给别的功能。
//
//  编号  命令                  说明
//  ----  --------------------  --------------------------------------------
//   1    Read                  进程内存读（mode 1-6）
//   2    Write                 进程内存写（mode 1-6）
//   3    Memory                内存操作族：protect / alloc / free / mdl-alloc / mdl-free
//   4    TransferStrong        强读写族：read / write（不走模式降级）
//   5    HideMemory            隐藏内存（PFN / PTE 级）
//   6    MemInfo               查内存属性（VAD 层）
//   7    ReadPhysical          物理地址读
//  10    ProcessHide           进程族：隐藏 / 防枚举（句柄策略）/ 查询
//  11    ProcessInfo           进程信息（PEB / 架构）
//  12    ProcessControl        进程挂起 / 恢复
//  13    ProcessDisguise       进程伪装（EPROCESS 名 + PEB 路径/命令行）
//  14    ProcessToken          令牌特权 提权 / 降权 / 查询
//  15    BlockCreate           禁止 / 解除创建新进程
//  16    HandleList            系统句柄枚举
//  17    HandleDuplicate       跨进程句柄复制
//  19    ProcessAttach         附加进程 / 线程调试族（按 action 区分）
//  20    ModuleInfo            目标模块基址 / 大小
//  21    ModuleList            目标模块清单
//  22    SystemModules         内核模块清单
//  25    WindowGuard           窗口族：反截图 / 防枚举 / 钩子启停 / 查询
//  26    SelfAudit             自检（私有+可执行区间 + 驱动隐藏状态）
//  30    InjectPath            按路径注入
//  31    InjectProbe           注入诊断探针
//  32    ImageBegin            字节注入：开始
//  33    ImageChunk            字节注入：分片
//  34    ImageCommit           字节注入：提交
//  35    ImageAbort            字节注入：放弃
//  38    Input                 键鼠回调注入
//  40    Stealth               驱动自身隐藏 / 状态查询
//  41    PurgeTraces           加载痕迹清理
//  42    ReadKernelLog         读内核环形日志（当前实现不落日志，恒 0 条）
//  43    SakEnable             初始化 SakDriver 的 KApi 表
//  46    Hwid                  硬件指纹伪造 / 拆钩（type 高位置 1 = 停）
//  47    File                  文件族：占用 / 解除占用 / 强删
//  50    Vt                    VT 控制面（op 区分：capability/attach/…/hook）
//  55    ShmAttach             共享内存通道：建立
//  56    ShmCall               共享内存通道：门铃
//  57    ShmDetach             共享内存通道：拆除
// ---------------------------------------------------------------------------

// ---- 1) 读写与内存 --------------------------------------------------------
inline constexpr uint32_t kIoctlRead = VEIL_CTL(1);
inline constexpr uint32_t kIoctlWrite = VEIL_CTL(2);
// 合并：原 kIoctlProtect(3) / kIoctlAlloc(4) / kIoctlFree(5) /
//       kIoctlMdlAlloc(9) / kIoctlMdlFree(10)
inline constexpr uint32_t kIoctlMemory = VEIL_CTL(3);
// 合并：原 kIoctlReadStrong(39) / kIoctlWriteStrong(40)
inline constexpr uint32_t kIoctlTransferStrong = VEIL_CTL(4);
// 原 kIoctlSakHideMemory(50)
inline constexpr uint32_t kIoctlHideMemory = VEIL_CTL(5);
inline constexpr uint32_t kIoctlMemInfo = VEIL_CTL(6);
inline constexpr uint32_t kIoctlReadPhysical = VEIL_CTL(7);

// ---- 2) 进程 --------------------------------------------------------------
// 合并：原 kIoctlHideProcess(37) / kIoctlListHiddenProcesses(42) /
//       kIoctlProtectionPolicy(19)  —— 隐藏、防枚举（句柄策略）、查询是一件事
inline constexpr uint32_t kIoctlProcessHide = VEIL_CTL(10);
inline constexpr uint32_t kIoctlProcessInfo = VEIL_CTL(11);
inline constexpr uint32_t kIoctlProcessControl = VEIL_CTL(12);
inline constexpr uint32_t kIoctlProcessDisguise = VEIL_CTL(13);
inline constexpr uint32_t kIoctlProcessToken = VEIL_CTL(14);
inline constexpr uint32_t kIoctlBlockCreate = VEIL_CTL(15);
inline constexpr uint32_t kIoctlHandleList = VEIL_CTL(16);
inline constexpr uint32_t kIoctlHandleDuplicate = VEIL_CTL(17);
// Independent, documented-callback policy. Does not touch process lists.
inline constexpr uint32_t kIoctlProtectionPolicy = VEIL_CTL(18);
// 附加进程 / 线程调试族（Attach / Detach / Query / Threads / ThreadSuspend /
// ThreadResume / GetContext / SetContext），说明见 docs\ProcessAttach.md。
inline constexpr uint32_t kIoctlProcessAttach = VEIL_CTL(19);

// ---- 3) 模块 --------------------------------------------------------------
inline constexpr uint32_t kIoctlModuleInfo = VEIL_CTL(20);
inline constexpr uint32_t kIoctlModuleList = VEIL_CTL(21);
inline constexpr uint32_t kIoctlSystemModules = VEIL_CTL(22);

// ---- 4) 窗口 / 自检 -------------------------------------------------------
// 合并：原 kIoctlProtectWindow(38) / kIoctlListProtectedWindows(43) /
//       kIoctlWinFilter(74) / kIoctlWinHook(75) / kIoctlSakAntiShot(53) /
//       kIoctlSakProtectWindow(55)  —— 反截图与防枚举是同一扇窗口的两面
inline constexpr uint32_t kIoctlWindowGuard = VEIL_CTL(25);
inline constexpr uint32_t kIoctlSelfAudit = VEIL_CTL(26);

// ---- 5) 注入 --------------------------------------------------------------
// 原 kIoctlFnInjectPath(47)
inline constexpr uint32_t kIoctlInjectPath = VEIL_CTL(30);
// 原 kIoctlFnProbe(48)
inline constexpr uint32_t kIoctlInjectProbe = VEIL_CTL(31);
inline constexpr uint32_t kIoctlImageBegin = VEIL_CTL(32);
inline constexpr uint32_t kIoctlImageChunk = VEIL_CTL(33);
inline constexpr uint32_t kIoctlImageCommit = VEIL_CTL(34);
inline constexpr uint32_t kIoctlImageAbort = VEIL_CTL(35);

// ---- 6) 输入 --------------------------------------------------------------
// 合并：原 kIoctlSakMouse(51) / kIoctlSakKeyboard(52) / kIoctlSakInput(76)
inline constexpr uint32_t kIoctlInput = VEIL_CTL(38);

// ---- 7) 驱动自身 / 痕迹 ---------------------------------------------------
// 合并：原 kIoctlStealthDriver(20) / kIoctlStealthQuery(21)
inline constexpr uint32_t kIoctlStealth = VEIL_CTL(40);
inline constexpr uint32_t kIoctlPurgeTraces = VEIL_CTL(41);
inline constexpr uint32_t kIoctlReadKernelLog = VEIL_CTL(42);
inline constexpr uint32_t kIoctlSakEnable = VEIL_CTL(43);

// ---- 8) 硬件 / 文件 -------------------------------------------------------
// 原 kIoctlSakHwid(54)
inline constexpr uint32_t kIoctlHwid = VEIL_CTL(46);
// 合并：原 kIoctlLockFile(11) / kIoctlUnlockFiles(12) / kIoctlDeleteFile(13)
inline constexpr uint32_t kIoctlFile = VEIL_CTL(47);

// ---- 9) VT ----------------------------------------------------------------
// 合并：原 22 / 24-36 共 14 条（capability / attach / detach / status / read /
//       write / cr3 / probe / diag / readEx / writeEx / cr3Key / pin / hook）
inline constexpr uint32_t kIoctlVt = VEIL_CTL(50);

// ---- 10) 共享内存通道 -----------------------------------------------------
inline constexpr uint32_t kIoctlShmAttach = VEIL_CTL(55);
inline constexpr uint32_t kIoctlShmCall = VEIL_CTL(56);
inline constexpr uint32_t kIoctlShmDetach = VEIL_CTL(57);

#pragma pack(push, 8)

// 读/写的走法。没有 auto：调用方必须显式选一条，驱动不会偷偷降级换路径。
//   1 virtual - 先 MmCopyVirtualMemory（不附加进程）；失败才附加 + Probe 直拷
//   2 mdl    - 附加进程 + 锁页 + 系统空间映射（跨页、大块、换出页都走这条）
//   3 locked - 只走锁页映射池，不附加进程（命中才成功，未命中返回 STATUS_NOT_FOUND）
//   4 force  - 强写：按页对齐只读锁页，再以可写映射落到系统空间，直接穿透页保护。
//             只对写方向有意义；读请求落到它时按 2 处理。
inline constexpr uint32_t kMemModeVirtual = 1;
inline constexpr uint32_t kMemModeMdl = 2;
inline constexpr uint32_t kMemModeLocked = 3;
inline constexpr uint32_t kMemModeForce = 4;
// 5 physical - 解析目标 CR3、手工走页表、物理拷贝。不附加进程，也不改 PTE。
inline constexpr uint32_t kMemModePhysical = 5;
// 6 pinned - 只走"已钉住的 CR3"：调用方先用 kIoctlVtPinCr3 把一个校验过的 CR3
//   （可带密钥解密）钉进驱动，之后每次读写不再解析 EPROCESS、不再 attach，直接用
//   那份页表基址走查。未钉住时返回 STATUS_NOT_FOUND，由调用方自己决定要不要先 pin。
//   语义与 kMemModeLocked 对称：两者都是"先登记、后免查找"的快路径。
inline constexpr uint32_t kMemModeCr3 = 6;
inline constexpr uint32_t kMemModeMax = kMemModeCr3;

// Read: in = ReadIn, out = ReadOut followed by `size` bytes.
struct ReadIn {
    uint32_t pid;
    uint32_t size;
    uint64_t address;
    uint32_t mode;      // kMemMode*
    uint32_t reserved;
};

struct ReadOut {
    uint32_t transferred;
    uint32_t reserved;
    // data follows, `size` bytes
};

// Write: in = WriteIn followed by `size` bytes, no output.
struct WriteIn {
    uint32_t pid;
    uint32_t size;
    uint64_t address;
    uint32_t mode;      // kMemMode*
    uint32_t reserved;
    // data follows
};
static_assert(sizeof(ReadIn) == 24, "ReadIn layout must stay 24 bytes");
static_assert(sizeof(WriteIn) == 24, "WriteIn layout must stay 24 bytes");

struct ProtectIn {
    uint32_t pid;
    uint32_t new_protect;  // PAGE_* value
    uint64_t address;
    uint64_t size;
};

struct ProtectOut {
    uint32_t old_protect;
    uint32_t reserved;
};

struct AllocIn {
    uint32_t pid;
    uint32_t protect;      // PAGE_* value
    uint64_t hint;         // desired address, 0 = anywhere
    uint64_t size;
    uint32_t alloc_type;   // MEM_COMMIT | MEM_RESERVE
    // 申请方式：
    //   0 普通    ZwAllocateVirtualMemory（VAD 里是 Private）
    //   1 映射    ZwCreateSection + ZwMapViewOfSection（VAD 里是 Section）
    //   2 锁页池  MDL 锁页 + 常驻系统映射（之后的读写不需要再附加目标）
    uint32_t method;
};

struct AllocOut {
    uint64_t address;
    uint64_t region_size;
    uint32_t slot;        // method=2 时有效：MdlFree 需要的槽位
    uint32_t method;      // 实际生效的申请方式（驱动可能降级，以这个为准）
};

struct FreeIn {
    uint32_t pid;
    uint32_t free_type;    // MEM_RELEASE / MEM_DECOMMIT
    uint64_t address;
    uint64_t size;
};

inline constexpr uint32_t kArchX64 = 0;
inline constexpr uint32_t kArchX86 = 1;

struct ProcessInfoIn {
    uint32_t pid;
    uint32_t reserved;
};

struct ProcessInfoOut {
    uint64_t image_base;   // from the PEB of the matching architecture
    uint64_t peb;          // native PEB (64-bit image on x64)
    uint64_t peb32;        // 32-bit PEB; 0 unless the target is a WOW64 process
    uint32_t arch;         // veilipc::kArchX64 / veilipc::kArchX86
    uint32_t is_wow64;     // 1 = 32-bit target running under WOW64
};

struct ModuleInfoIn {
    uint32_t pid;
    uint32_t name_length;  // characters, 0 = main module
    wchar_t name[64];
};

struct ModuleInfoOut {
    uint64_t base;
    uint64_t size;
    uint32_t found;        // 1 = resolved
    uint32_t arch;         // architecture the module list was read from
};

static_assert(sizeof(ProcessInfoOut) == 32, "ProcessInfoOut layout must stay 32 bytes");
static_assert(sizeof(ModuleInfoOut) == 24, "ModuleInfoOut layout must stay 24 bytes");

// Module listing: the caller caps the entry count, the driver fills as many as fit
// and reports how many it produced. One shape serves both target bitnesses.
inline constexpr uint32_t kMaxModuleListEntries = 512;
inline constexpr uint32_t kMaxModuleListChars = 64;

struct ModuleListIn {
    uint32_t pid;
    uint32_t capacity;  // entries the caller's buffer can hold
};

struct ModuleListEntry {
    uint64_t base;
    uint64_t size;
    uint32_t name_length;  // characters actually stored
    uint32_t reserved;
    wchar_t name[kMaxModuleListChars];
};

struct ModuleListOut {
    uint32_t count;      // entries written
    uint32_t arch;       // architecture the list was read from
    uint32_t truncated;  // 1 = the loader had more modules than capacity
    uint32_t reserved;
};

static_assert(sizeof(ModuleListEntry) == 152, "ModuleListEntry layout changed");
static_assert(sizeof(ModuleListOut) == 16, "ModuleListOut layout changed");

// ---- 锁页映射池 ---------------------------------------------------------
// 语义：在目标进程里分配内存 → 锁住物理页 → 常驻映射到系统空间 → 记住这段
// 关系。之后对该范围的读写不再附加目标进程，直接拷系统映射，省掉 probe 与
// 附加/解附这两笔固定开销。
//
// 槽位是每个句柄的资源：句柄关闭时驱动会把该句柄名下的映射全部拆掉，池不会
// 跟着泄漏。上限固定，失败返回 STATUS_INSUFFICIENT_RESOURCES。
inline constexpr uint32_t kMaxMdlSlots = 16;
// 单块上限 8 MiB：锁页是"物理内存承诺"，16 个槽位 × 8 MiB 才是可控的账。
inline constexpr uint64_t kMaxMdlBytes = 8ull * 1024ull * 1024ull;

// ---- 物理内存分配 -------------------------------------------------------
// MmAllocatePagesForMdlEx 直接拿物理页，再映射进目标进程；页面常驻，不经过
// 页面文件。释放必须走 FreeMemory（或对应的物理释放路径），不能按普通
// VirtualFree 处理。槽位是驱动级资源，句柄关闭/驱动卸载时统一回收。
inline constexpr uint32_t kMaxPhysicalSlots = 16;
inline constexpr uint64_t kMaxPhysicalBytes = 64ull * 1024ull * 1024ull;

struct MdlAllocIn {
    uint32_t pid;
    uint32_t protect;      // PAGE_* value
    uint64_t hint;         // 期望地址，0 = 由系统挑
    uint64_t size;
};

struct MdlAllocOut {
    uint64_t address;      // 目标进程里的地址（x86 目标保证低于 4 GB）
    uint64_t region_size;  // 实际保留的字节数
    uint32_t slot;         // 槽位号，释放时可用（释放按地址查也行）
    uint32_t reserved;
};

struct MdlFreeIn {
    uint32_t pid;
    uint32_t slot;         // 0xFFFFFFFF = 按 address 匹配
    uint64_t address;
};

// 读写模式的第三种：kMemModeLocked。只有先做过 MDL 分配登记、且地址落在该
// 句柄名下的映射范围内时才走这条路径；否则返回 STATUS_NOT_FOUND，由调用方
// 换模式重试，不会悄悄读成 0。

// ---- 文件占用 -----------------------------------------------------------
// 句柄级资源，同上：关闭句柄时全部释放，不会留下永久占用的文件。
inline constexpr uint32_t kMaxLockedFiles = 16;
inline constexpr uint32_t kMaxLockPathChars = 260;

struct LockFileIn {
    uint32_t length;       // path 里有效字符数（不含结尾 0）
    uint32_t reserved;
    wchar_t path[kMaxLockPathChars];   // Windows 绝对路径，C:\... 或 \??\C:\...
};

struct LockFileOut {
    uint32_t index;        // 分配到的槽位
    uint32_t count;        // 处理后该句柄总共占用的文件数
    uint32_t created;      // 1 = 本槽位是新建，0 = 该文件已占用过
    uint32_t reserved;
};

// ---- 注入 / 投递 ---------------------------------------------------------
// x64 目标三种模式都可用；x86 目标由 client 准备 32 位 stub，再由原生
// 32 位 bootstrap 建线程。手动映射只支持 x64。
inline constexpr uint32_t kInjectFlagWait = 0x1;   // 等远程线程结束再返回（APC/RIP 模式忽略）
// 注意：这里**没有** kInjectFlagPrepareOnly。
// 旧版定义了一个 0x2 的"只准备不建线程"，但 core\inject 里没有任何代码读它，
// 线上协议也没有承载它的字段；唯一的引用是把引擎位误塞进保护字段
// （client\memory\manualmap32.cpp），属于静默失效。要做这个能力，
// 必须先在 FnInjectPathIn 里加真正的字段，再来加引擎位。
// 允许 RIP 劫持。默认关闭；自动模式不会选择 RIP。
inline constexpr uint32_t kInjectFlagAllowRip = 0x4;
// 载荷（路径 / 代码页）改用 CR3 + 页表 + 物理拷贝写入，不附加进程。
inline constexpr uint32_t kInjectFlagVtWrite = 0x8;
// 加载完成后把模块从 PEB 三条加载链表里摘掉；只摘链，不释放映像。
inline constexpr uint32_t kInjectFlagHideModule = 0x10;
// 注入完成后擦掉并释放目标里的 stub 页。
inline constexpr uint32_t kInjectFlagWipeStub = 0x20;
// 映像写完后把 PE 头（前 0x1000）抹成 0。
inline constexpr uint32_t kInjectFlagEraseHeaders = 0x40;
// 只映射，不执行 DllMain。
inline constexpr uint32_t kInjectFlagNoEntry = 0x80;
// thunk 优先写进已加载模块的代码洞；没有洞时允许落到独立分配页。
inline constexpr uint32_t kInjectFlagAllowThunkPage = 0x100;
// 线程起点不伪装：直接以载荷页为入口，不做 RtlUserThreadStart 栈伪装。
inline constexpr uint32_t kInjectFlagPlainThread = 0x400;
// 建线程后调用 ZwSetInformationThread(ThreadHideFromDebugger)。
inline constexpr uint32_t kInjectFlagHideThread = 0x800;

// 不建线程，把入口 thunk 作为用户态 APC 排到目标自己的线程。
inline constexpr uint32_t kInjectFlagApcTrigger = 0x2000;

// 内存申请方式：0 普通 / 1 PTE 修改 / 2 映射，用下面两位表示。
inline constexpr uint32_t kInjectFlagAllocPte = 0x4000;
inline constexpr uint32_t kInjectFlagAllocMap = 0x8000;
// 跳过逐节设置保护，整块保持 RWX。由 kProtectSectionGuard 的**缺席**产生，
// 调用方不要直接置这一位（它是引擎层标志）。
inline constexpr uint32_t kInjectFlagNoProtect = 0x10000;
// IAT 依赖预加载允许使用目标内建线程调用 LoadLibraryW。
inline constexpr uint32_t kInjectFlagDepThread = 0x20000;
// 注意：这里**没有** kInjectFlagKeepHeaders / kInjectFlagKeepModule。
// 旧版那两位是"取消位"，从来没有被引擎读过（全仓 0 处消费），
// 而且新协议里"不抹头 / 不摘链"就是不置对应的 kProtect* 位，不需要再有一个反向开关。

// ---- 保护方式（可叠加；0 = 完全不做保护）----------------------------------
// 语义（v69 起）：
//   * **0 = 不保护**。注入按最原始形态落下去：整块 RWX、执行桩落载荷页、
//     线程起点不伪装、保留 PE 头、模块留在 PEB 加载链里。
//   * 每一位都是一个正向能力，用 | 叠加：kProtectEraseHeaders | kProtectHideModule。
//   * 没有"取消位"。旧版的 kProtectKeepHeaders / kProtectKeepModule /
//     kProtectNoSectionGuard / kProtectPlainThread 已全部删除 ——
//     "不做"就是不置位；再留一个反向位只会让 0 的含义分裂成两套。
//
// bit  名字                  含义
// 0x01 kProtectEraseHeaders  映像写完后把 PE 头（前 0x1000）清零
// 0x02 kProtectHideModule    加载完成后从 PEB 三条加载链摘除（只摘链，不释放映像）
// 0x04 kProtectSectionGuard  按节属性逐节设置页保护；不置位则整块保持 RWX
// 0x08 kProtectHideThread    线程起点伪装到代码洞 + ThreadHideFromDebugger；
//                            不置位则执行桩落载荷页、线程起点就是载荷本身
// 0x10 kProtectSkipEntry     只映射，不执行 DllMain（纯数据模块 / 手工跑入口）
// 0x20 kProtectDepThread     IAT 依赖允许用目标线程 LoadLibraryW 兜底加载
inline constexpr uint32_t kProtectNone = 0;
inline constexpr uint32_t kProtectEraseHeaders = 0x01;
inline constexpr uint32_t kProtectHideModule = 0x02;
inline constexpr uint32_t kProtectSectionGuard = 0x04;
inline constexpr uint32_t kProtectHideThread = 0x08;
inline constexpr uint32_t kProtectSkipEntry = 0x10;
inline constexpr uint32_t kProtectDepThread = 0x20;
inline constexpr uint32_t kProtectAll = 0x3F;

// 常用组合：抹头 + 摘链 + 逐节保护 + 伪装线程（= 旧版 flags=0 的行为）。
// 新调用方要保护就必须显式写出来，不要假设"默认是保护的"。
inline constexpr uint32_t kProtectRecommended =
    kProtectEraseHeaders | kProtectHideModule | kProtectSectionGuard | kProtectHideThread;

// 只允许上面这 6 位：别的位置没有定义，传进来一律参数错（不静默忽略）。
inline constexpr bool IsProtectFlagsValid(uint32_t flags) {
    return (flags & ~kProtectAll) == 0;
}

// 引擎层标志（core\inject 内部用的老位，值不再变）。翻译函数在
// veil_inject.cpp：协议位 -> 引擎位，一张 switch，一眼能对上。
// detail 位 —— 注入过程中"值得知道但不算失败"的事实，用于解释结果。
inline constexpr uint32_t kInjectDetailThreadLaundered = 0x1;  // 线程起点在代码洞里
inline constexpr uint32_t kInjectDetailLauncherCave = 0x2;     // 跳板/入口落在代码洞
inline constexpr uint32_t kInjectDetailHeadersErased = 0x4;    // PE 头已抹
inline constexpr uint32_t kInjectDetailTlsSkipped = 0x8;       // 映像有 TLS 回调，未处理
inline constexpr uint32_t kInjectDetailDependencyMapped = 0x10; // 有依赖由驱动现映射
inline constexpr uint32_t kInjectDetailPlainThread = 0x20;      // 没能伪装线程起点
inline constexpr uint32_t kInjectDetailMainThread = 0x40;       // 劫持的是主线程（tid==pid）
inline constexpr uint32_t kInjectDetailCaveCode = 0x80;         // 加载桩落在代码洞
// 目标自己拒绝了这次加载（LoadLibraryW 返回 NULL，线程退出码 0）。
// 说明注入链已经通到加载器，只是目标策略不允许；换内核映射模式可绕过加载器。
inline constexpr uint32_t kInjectDetailLoaderRefused = 0x100;

// ---- 注入模式 --------------------------------------------------------------
// 1 = APC 投递，2 = 劫持线程 RIP，3 = 内核手动映射。
// 三条路径最终都把 PE 载荷放到目标里，区别只在"用什么方式让入口跑起来"。
inline constexpr uint32_t kInjectModeThread = 1;
inline constexpr uint32_t kInjectModeRipHijack = 2;
inline constexpr uint32_t kInjectModeKernelMap = 3;
inline constexpr uint32_t kInjectModeMin = kInjectModeThread;
inline constexpr uint32_t kInjectModeMax = kInjectModeKernelMap;

inline constexpr bool IsInjectModeSupported(uint32_t mode) {
    return mode >= kInjectModeMin && mode <= kInjectModeMax;
}

// 注入架构：由调用方决定（学 Qs 的 Bits 参数）。0 才让驱动按目标实际架构判断，
// 其余值一律按调用方说的算，避免"驱动自己猜完再拒绝"这种来回。
inline constexpr uint32_t kInjectBitsAuto = 0;
inline constexpr uint32_t kInjectBitsX64 = 64;
inline constexpr uint32_t kInjectBitsX86 = 32;

// stage 说明失败停在哪一步：
//   1 打开目标进程  2 架构判断  3 定位模块  4 解析导出
//   5 分配目标内存  6 写入 stub/路径  7 创建线程/插入 APC  8 挂起并改 Rip
//   11 载荷已提交但模块未出现  12 APC 已排队但目标无线程可执行，已回退建线程
// status 带回原始 NTSTATUS：IOCTL 本身只在参数非法时失败，业务失败走这里，
// stage 和错误码都能送到调用方。
//
// 投递方式最终都落到同一套两段 stub：
//   跳板 stub 在目标里建线程；加载 stub 调 LoadLibraryW 后结束自己的线程。
// APC 和 Rip 劫持只负责让跳板跑起来，这样加载发生在干净线程里，避免撞上
// 被中断线程持有的加载器锁。
struct InjectOut {
    uint32_t thread_id;     // 实际用到的线程（建线程方式回传新线程，APC/RIP 回传被插/被劫持的线程）
    uint32_t stage;
    uint32_t arch;
    uint32_t used;          // 实际生效的方式（自动降级后可能是 Rip）
    uint32_t reserved;
    int32_t status;
    uint64_t stub_address;  // 目标里本次尝试的入口（跳板 / APC 入口，用于诊断）
    uint64_t loader_address; // 目标里真正调 LoadLibraryW 的线程入口（用户态兜底必须用它）
    uint64_t param_address; // 目标里路径字符串的地址（也是结果槽的基准）
    uint64_t manual_base;   // LoadLibrary 被拒后，映射器的目标基址
    uint64_t manual_entry;  // 映射器调用的 DllMain 地址
    uint32_t manual_entry_result; // DllMain 返回 TRUE/FALSE
    uint32_t manual_mapped; // 1 = 最终生效的是兼容手动映射
    // 失败明细。stage 只说"停在第几步"，这里说"卡在哪个模块/哪个符号"——
    // 注入失败十次有八次是依赖没加载或导入符号对不上，光看 stage=4 没法排查。
    char failed_module[32];   // 例如 "vcruntime140.dll"
    char failed_symbol[64];   // 例如 "?foo@@YAHXZ" 或 "#123"
    uint32_t detail;          // kInjectDetail* 位
    uint32_t reserved2;
};

// ---- 状态查询（只读，贯穿 Sys -> Lib -> GUI）-------------------------
//   kIoctlListHiddenProcesses：当前被"隐藏/保护"的进程表（stealth 的 g_hidden）
//   kIoctlListProtectedWindows：当前被"防截屏"的窗口表（g_windows）
// 两者都是"驱动确实还留着状态"的地方（隐藏/防截图属于用户要求保留状态的两类），
// 查询只读，不改表、不改链表。

// ---- MDL 共享内存通道（三条命令替代"每条命令一次 DeviceIoControl"）------
//   kIoctlShmAttach：分配 + 建 MDL + 映射进调用方进程，返回用户态基址（带缓冲）
//   kIoctlShmCall  ：门铃，不带任何缓冲区；执行共享区 header 里那条请求
//   kIoctlShmDetach：解映射、释放；句柄关闭时驱动也会自己收
// 共享区布局见 shm.h。attach 之后，原来那 40 多条命令的编号原样复用，
// 只是不再各自占一次 IOCTL 往返。
// ---- 唯一的注入入口 ---------------------------------------------------
// 输入 = FnInjectPathIn（pid / mode 1..3 / alloc / flags / path[260]）
// 输出 = FnInjectOut（ok / reason / status / 目标内地址 / 大小 / 实际生效的方式）
// 驱动自己 ZwReadFile 读 DLL —— 20 MB 的映像也不受 METHOD_BUFFERED 4 MiB 限制。
// 三种 mode 的差别只在"怎么让载荷跑起来"，见 protocol.h 顶部注入说明。
// 自检探针：注入失败时逐项确认打开进程、查模块、分配、写入、读回校验。
// 每步的 NTSTATUS 都回给用户态，用来区分"分配不了"和"写不进"。

// ---- 分段上传（字节数组注入）---------------------------------------------
// 一条 IOCTL 的输入上限是 4 MiB，大 DLL 不能一次塞进去。这里拆成：
//   Begin  —— 告诉驱动 pid / 总大小 / alloc / flags，返回 token 和本通道最大分片。
//   Chunk  —— token + offset + 分片字节，可以重复，乱序会报错。
//   Commit —— 用已收到的字节按 mode 3 映射，随后释放缓冲。
//   Abort  —— 主动放弃；句柄关闭或驱动卸载时也会清理。
// 分片大小不超过 kMaxImageChunk，单条请求始终在 4 MiB 内。

// ---- 加载痕迹清理（IOCTL 73）---------------------------------------------
// 恢复 v66 删除的 kIoctlPurgeTraces。语义与当年不同：
//   * 只由用户态显式发，DriverEntry / DriverUnload 都不会自动跑；
//   * 定位失败就不写（宁可留痕迹，也不写坏内核内存）；
//   * 抹 DriverName 单独用 keep_name 位控制 —— 清理后还要继续通信时必须带它，
//     否则 SCM 按 \Driver\<名字> 找不到对象，sc stop 会永远失败。
// 一次清理的典型顺序（用户态）：
//   1) 发 IOCTL 73 flags=kPurgeFlagAllKeepName  → 摘 PsLoadedModuleList，保留 DriverName
//   2) 关闭设备句柄
//   3) ControlService(STOP)                     → 驱动卸载
//   4) 发 IOCTL 73 已经不可能（设备已关），所以名字由用户层在 STOP 之前决定：
//      要抹名字就把 keep_name 去掉，但必须在 STOP **之后**不再需要按名字找它。

// ===========================================================================
//  窗口枚举隐藏（kIoctlWinFilter / kIoctlWinHook）
//
//  缺口背景：protect_window 的 win32k 调用重定向钩子早就编进驱动了，
//  但它过滤用的那张"保护项表"（protect_filter）从来没有入口能往里加东西 ——
//  钩子装上也一条都不会隐藏。这两个 IOCTL 就是补这个缺口：
//    * kIoctlWinFilter：往保护项表里加 / 删 / 查 / 清（pid、hwnd、threadid）
//    * kIoctlWinHook  ：启停钩子（钩子只做"单次调用重定向"，不改内核代码、不改表）
//
//  语义：命中保护项的窗口，对**其它进程**的窗口枚举 / 取标题 / 取类名 / 取 DC /
//  WindowFromPoint / PostMessage / GetWindowDisplayAffinity 全部不可见；
//  被保护进程自己访问仍然正常（否则自己也看不见自己的窗口）。
// ===========================================================================

inline constexpr uint32_t kWinFilterActionAdd = 1;    // 加一条（pid/hwnd/threadid 至少一个）
inline constexpr uint32_t kWinFilterActionSub = 2;    // 删一条（三字段全匹配）
inline constexpr uint32_t kWinFilterActionQuery = 3;  // 查当前表（只读）
inline constexpr uint32_t kWinFilterActionClear = 4;  // 清空整张表

inline constexpr uint32_t kMaxWinFilterEntries = 32;

struct WinFilterIn {
    uint32_t action;      // kWinFilterAction*
    uint32_t pid;         // 0 = 不按进程过滤
    uint32_t hwnd;        // 0 = 不按窗口过滤
    uint32_t thread_id;   // 0 = 不按线程过滤
};

struct WinFilterEntry {
    uint32_t pid;
    uint32_t hwnd;
    uint32_t thread_id;
    uint32_t reserved;
};

// 输出 = WinFilterOut + 紧跟其后的 WinFilterEntry[count]。
struct WinFilterOut {
    uint32_t count;        // 本次写回的条数
    uint32_t total;        // 表里的总条数（可能 > capacity）
    uint32_t added;        // Add/Sub/Clear 实际生效的条数
    int32_t status;        // 原始 NTSTATUS（0 = 正常）
};

inline constexpr uint32_t kWinHookActionStart = 1;   // 装钩子
inline constexpr uint32_t kWinHookActionStop = 2;    // 拆钩子（还原）
inline constexpr uint32_t kWinHookActionQuery = 3;   // 只查状态，不动钩子

struct WinHookIn {
    uint32_t action;     // kWinHookAction*
    // Start 时用来把 win32k 映射进当前地址空间的 GUI 进程 pid。
    // 0 = 用发起 IOCTL 的进程自己（它必须是 GUI 会话进程，否则解析不到 win32k）。
    uint32_t gui_pid;
};

struct WinHookOut {
    uint32_t active;        // 1 = 钩子当前在跑
    uint32_t functions;     // 成功解析到的 NtUser* 函数个数（Start/Query 时有效）
    uint32_t entries;       // 保护项表当前条数
    int32_t status;         // 原始 NTSTATUS（0 = 正常）
};

// ===========================================================================
//  输入注入（键鼠回调）—— kIoctlSakInput
//
//  直接调 class driver 的 service callback（mouclass / kbdclass），不经用户态
//  SendInput，也没有注入痕迹。回调指针是**只读解析**出来的，不安装任何钩子，
//  所以没有"停止"这一步，也不影响卸载。
// ===========================================================================

inline constexpr uint32_t kInputKindMouse = 1;
inline constexpr uint32_t kInputKindKeyboard = 2;

// 鼠标：dx / dy 相对位移，button_flags 用 MOUSE_INPUT_DATA 的位
//       （0x01 左按下 / 0x02 左抬起 / 0x04 右按下 / 0x08 右抬起 …）。
// 键盘：make_code 是扫描码（0x1E = 'A'），flags 0 = 按下、1 = 抬起。
struct InputIn {
    uint32_t kind;          // kInputKind*
    int32_t dx;
    int32_t dy;
    uint32_t button_flags;
    uint32_t make_code;
    uint32_t flags;
};

// ===========================================================================
//  进程伪装 —— kIoctlProcDisguise
//
//  三件事，全部可逆（原值保存在驱动里，Restore 时写回）：
//    * EPROCESS->ImageFileName（16 字节，进程枚举看到的名字）
//    * PEB->ProcessParameters->ImagePathName（完整路径）
//    * PEB->ProcessParameters->CommandLine（命令行）
//  不做 Token SID 改写：那是不可逆的结构覆盖，写错一次就是权限体系崩坏。
// ===========================================================================

inline constexpr uint32_t kDisguiseActionApply = 1;   // 伪装成请求里的名字/路径
inline constexpr uint32_t kDisguiseActionRestore = 2; // 写回原值
inline constexpr uint32_t kDisguiseActionQuery = 3;   // 查是否处于伪装状态

inline constexpr uint32_t kMaxDisguiseNameChars = 64;   // ImageFileName 只有 15+1
inline constexpr uint32_t kMaxDisguisePathChars = 260;

struct ProcDisguiseIn {
    uint32_t action;      // kDisguiseAction*
    uint32_t pid;
    // 只给 name 时，路径与命令行保持不动；空串 = 这一项不改。
    wchar_t name[kMaxDisguiseNameChars];
    wchar_t path[kMaxDisguisePathChars];
    wchar_t command_line[kMaxDisguisePathChars];
};

struct ProcDisguiseOut {
    uint32_t applied;          // 1 = 该 pid 当前处于伪装状态
    uint32_t name_changed;
    uint32_t path_changed;
    uint32_t cmdline_changed;
    int32_t status;
};

// ===========================================================================
//  Token 提权 / 降权 —— kIoctlProcToken
//
//  只动**特权位**（Privileges），不动 SID / Owner / Integrity Level。
//  提权 = 把一组高价值特权在目标令牌里启用；降权 = 禁用并移除。均可逆。
// ===========================================================================

inline constexpr uint32_t kTokenActionElevate = 1;
inline constexpr uint32_t kTokenActionDemote = 2;
inline constexpr uint32_t kTokenActionQuery = 3;

struct ProcTokenIn {
    uint32_t action;      // kTokenAction*
    uint32_t pid;
};

struct ProcTokenOut {
    uint32_t enabled;     // 操作后处于 enabled 状态的特权个数
    uint32_t known;       // 我们关心的特权总数
    int32_t status;
    uint32_t reserved;
};

// ===========================================================================
//  禁止创建新进程 —— kIoctlBlockCreate
//
//  PsSetCreateProcessNotifyRoutineEx 回调里把 CreationStatus 设成
//  STATUS_ACCESS_DENIED，任何新进程都起不来。解除/卸载必须注销回调。
// ===========================================================================

inline constexpr uint32_t kBlockCreateActionEnable = 1;
inline constexpr uint32_t kBlockCreateActionDisable = 2;
inline constexpr uint32_t kBlockCreateActionQuery = 3;

struct BlockCreateIn {
    uint32_t action;
    uint32_t reserved;
};

struct BlockCreateOut {
    uint32_t active;
    uint32_t blocked;     // 累计拦下的创建次数
    int32_t status;
    uint32_t reserved;
};

// ===========================================================================
//  查内存属性 —— kIoctlMemInfo
//
//  返回地址所在 VAD 区间的状态：提交/保留、保护属性、内存类型、区间范围。
//  反作弊按"私有 + 可执行"抓未背书内存，这条就是用同一判据反查自己。
// ===========================================================================

struct MemInfoIn {
    uint32_t pid;
    uint32_t reserved;
    uint64_t address;
};

struct MemInfoOut {
    uint64_t base;
    uint64_t region_size;
    uint32_t protect;       // PAGE_* 值
    uint32_t state;         // MEM_COMMIT / MEM_RESERVE / MEM_FREE
    uint32_t type;          // MEM_IMAGE / MEM_MAPPED / MEM_PRIVATE
    uint32_t executable;    // 1 = 保护属性含执行权
    uint32_t private_mem;   // 1 = MEM_PRIVATE（未背书）
    int32_t status;
};

// 清理标志（与 core\stealth\traces.h 的 kPurgeFlag* 一一对应）。
inline constexpr uint32_t kPurgeFlagKeepName = 0x1;   // 保留 DriverObject->DriverName
inline constexpr uint32_t kPurgeFlagModuleList = 0x2;  // 摘 PsLoadedModuleList
// 默认安全集：全部清、但保留名字（清理后驱动继续通信）。
//  清理范围只有 PsLoadedModuleList：别的内核表没有稳定定位方式，收益与风险不成比例。

inline constexpr uint32_t kPurgeFlagAllKeepName =
kPurgeFlagKeepName | kPurgeFlagModuleList;
// 默认安全集 + 抹名字（驱动马上就要卸载）。
inline constexpr uint32_t kPurgeFlagAll =
kPurgeFlagModuleList;

struct PurgeTracesIn {
    uint32_t flags;       // kPurgeFlag*
    uint32_t reserved;
};

// done：实际完成的动作位（kPurgeDone*）；reason：0 = 没有失败项。
inline constexpr uint32_t kPurgeDoneModuleList = 0x4;
inline constexpr uint32_t kPurgeDoneDriverName = 0x8;

inline constexpr uint32_t kPurgeReasonOk = 0;
inline constexpr uint32_t kPurgeReasonNoTarget = 1;   // 定位不到 ntoskrnl 结构
inline constexpr uint32_t kPurgeReasonFault = 2;      // 访问异常（已回滚）
inline constexpr uint32_t kPurgeReasonNotListed = 3;  // 表里没有自己的条目
inline constexpr uint32_t kPurgeReasonUnsafe = 4;     // 时机不安全（IRQL 高于 PASSIVE）

struct PurgeTracesOut {
    uint32_t done;        // kPurgeDone* 位组合
    uint32_t reason;      // kPurgeReason*
    uint32_t module_listed;     // 清理前是否还在模块链上（1 = 在）
};

inline constexpr uint32_t kMaxImageBytes = 64u * 1024u * 1024u;   // 单次上传上限
inline constexpr uint32_t kMaxImageChunk = 3u * 1024u * 1024u;    // 单片上限（留出余量）
inline constexpr uint32_t kMaxImageSessions = 4;                  // 同时最多几路上传

struct ImageBeginIn {
    uint32_t pid;
    uint32_t size;      // 完整映像字节数
    uint32_t mode;      // 注入方式
    uint32_t alloc;     // kAlloc*（0 普通 / 1 Section / 2 连续提交 RW / 3 物理内存）
    uint32_t flags;     // 保护方式（kProtect*，可 | 叠加）；0 = 不做任何保护
};

struct ImageBeginOut {
    uint32_t token;      // 0 = 失败
    uint32_t max_chunk;  // 本条通道允许的最大分片
    int32_t status;      // 失败原因（NTSTATUS）
    uint32_t reserved;
};

struct ImageChunkIn {
    uint32_t token;
    uint32_t offset;
    uint32_t size;       // 本分片字节数，紧跟结构体
    uint32_t reserved;
    // data follows
};

struct ImageCommitIn {
    uint32_t token;
    uint32_t pid;
    uint32_t mode;
    uint32_t alloc;
    uint32_t flags;
};

struct FnProbeIn {
    uint32_t pid;
    uint32_t alloc;       // 0 普通 VirtualAlloc / 1 Section 映射 / 2 连续提交 RW / 3 物理内存
    uint32_t write_mode;  // 1 直拷 / 2 MDL / 3 锁页池 / 4 强写 / 5 物理 / 6 CR3
    uint32_t pattern;     // 要写入的 4 字节图案
};

struct SakHideMemoryIn {
    uint32_t pid;
    uint32_t attribute;   // MM_READONLY / MM_READWRITE / MM_NOACCESS ...
    uint64_t address;
};

struct SakMouseIn {
    int32_t dx;
    int32_t dy;
    uint16_t buttonFlags;
    uint16_t buttonData;
};

struct SakKeyboardIn {
    uint16_t makeCode;
    uint16_t flags;
};

struct SakAntiShotIn {
    uint64_t windowHandle;
    uint32_t value;        // 0 清除 / 1 WDA_EXCLUDEFROMCAPTURE / 0x11 WDA_MONITOR
    uint32_t reserved;
};

struct SakHwidIn {
    uint32_t type;
    uint32_t reserved;
};

struct FnProbeOut {
    uint32_t ok;               // 1 = 全部通过
    uint32_t failed_step;      // 失败步骤号（0 = 没有失败）
    uint32_t status;           // 失败步骤的 NTSTATUS
    uint32_t step_count;       // 总步骤数
    uint64_t address;          // 目标里分配到的地址
    uint64_t region_size;      // 实际分配大小
    uint32_t step_status[8];   // 每步状态（0 = 成功）
    uint32_t log_status;       // 驱动日志最近一次打开失败的 NTSTATUS（0 = 正常）
    uint32_t log_attempts;     // 尝试次数（1 = 打开失败过）
    wchar_t log_path[260];     // 驱动日志实际落点（空 = 没打开）
    uint32_t file_status[5];   // 5 个候选路径各自的建文件 NTSTATUS（0 = 成功）
};

// 内存申请方式（alloc）：注入 / AllocMemory 时目标里那块内存怎么来。
// **用户侧与驱动侧一一对应**：这里写 1，驱动侧就是 Section，中间没有翻译表。
//   0 普通   —— ZwAllocateVirtualMemory 私有提交（VAD = Private）
//   1 Section —— ZwCreateSection + ZwMapViewOfSection（VAD = Section）
//   2 连续提交 —— 按整幅大小一次提交 RW，写完逐节改保护（不碰页表物理层）
//   3 物理内存 —— MmAllocatePagesForMdlEx 直接拿物理页，再映射进目标进程；
//                 页面常驻、不经过页面文件，释放时必须走 FreeMemory/物理释放路径
inline constexpr uint32_t kAllocDefault = 0;
inline constexpr uint32_t kAllocMap = 1;       // Section
inline constexpr uint32_t kAllocContiguous = 2; // 连续提交 RW
inline constexpr uint32_t kAllocPhysical = 3;   // 物理页直映射
inline constexpr uint32_t kAllocMax = kAllocPhysical;

// alloc 对三种 mode 都有效：0 普通 / 1 Section / 2 连续提交 / 3 物理内存；越界值直接拒绝。

inline constexpr bool InjectModeSupportsAlloc(uint32_t mode, uint32_t alloc) {
    if (!IsInjectModeSupported(mode)) {
        return false;
    }
    return alloc <= kAllocMax;
}

struct FnInjectPathIn {
    uint32_t pid;
    uint32_t mode;      // 1 APC / 2 RIP 劫持 / 3 内核手动映射
    uint32_t alloc;     // kAlloc*，见 InjectModeSupportsAlloc()
    uint32_t flags;     // 保护方式（kProtect*，可 | 叠加）；0 = 不做任何保护
    wchar_t path[kMaxInjectPathChars];
};

// 注入结果。ok / reason 是老字段（FnBoolOut 兼容），后面是细节：
//   stage  —— 失败停在哪一步（见 inject_internal.h 的 kStage*）
//   status —— 驱动内部 NTSTATUS（0 = 正常）
//   base / mem_size —— 目标里载荷的地址与大小（mode 1/2 是分配区，mode 3 是映像基址）
//   used   —— 实际生效的 mode（现在恒等于请求里的 mode，保留字段便于将来对照）
struct FnInjectOut {
    uint32_t ok;
    uint32_t reason;
    uint32_t stage;
    int32_t status;
    uint64_t base;
    uint32_t mem_size;
    uint32_t used;
};

struct FnBoolOut {
    uint32_t ok;      // 1 = 成功，0 = 失败
    uint32_t status;  // 0 = 正常；非 0 是内部错误码，只用于排查
};

inline constexpr uint32_t kMaxHiddenListEntries = 32;   // 与 kMaxHideProcessEntries 对齐
inline constexpr uint32_t kMaxWindowListEntries = 16;   // 与 kMaxWindowEntries 对齐

struct ListQueryIn {
    uint32_t capacity;      // 调用方能接多少条
    uint32_t reserved;
};

// flags 位：bit0 = 已从 ActiveProcessLinks 摘下（真的隐藏了）
//           bit1 = 句柄保护生效（PROTECT 策略）
struct HiddenProcessEntry {
    uint32_t pid;
    uint32_t flags;
    char image[32];         // 映像名（不含路径），拿不到时为空串
};

struct HiddenProcessListOut {
    uint32_t count;         // 实际写入条数
    uint32_t total;         // 驱动里的总条数（可能 > capacity）
    uint32_t capacity;
    uint32_t reserved;
};

struct ProtectedWindowEntry {
    uint64_t hwnd;
    uint32_t pid;           // 窗口归属进程（入表时记录，0 = 未知）
    uint32_t attributes;    // WDA_* 值（0x11 / 0x1）
};

struct ProtectedWindowListOut {
    uint32_t count;
    uint32_t total;
    uint32_t capacity;
    uint32_t reserved;
};

struct DeleteFileIn {
    uint32_t length;        // path 里的字符数，不含结尾 0
    uint32_t flags;         // bit0=1 只做探测不真删（留给调用方做预检）
    wchar_t path[kMaxLockPathChars];
};

// via: 1 = FileDispositionInformationEx（POSIX 语义，能删被映射的镜像）
//      2 = 退化成 FileDispositionInformation（老系统上能删普通文件）
// status 带回原始的 NTSTATUS，用户层不用再翻译一遍。
struct DeleteFileOut {
    uint32_t deleted;
    int32_t status;
    uint32_t via;
    uint32_t reserved;
};

// ---- system observation / control ----------------------------------
inline constexpr uint32_t kMaxKernelModules = 512;
inline constexpr uint32_t kMaxKernelModulePathChars = 260;
inline constexpr uint32_t kMaxSystemHandles = 256;
inline constexpr uint32_t kMaxObjectTypeChars = 64;

struct SystemModuleListIn {
    uint32_t capacity;
    uint32_t reserved;
};

struct SystemModuleEntry {
    uint64_t image_base;
    uint64_t image_size;
    uint32_t load_order;
    uint32_t flags;
    uint32_t name_length;
    uint32_t reserved;
    wchar_t path[kMaxKernelModulePathChars];
};

struct SystemModuleListOut {
    uint32_t count;
    uint32_t truncated;
    uint64_t total;
};

struct HandleListIn {
    uint32_t owner_pid;   // 0 = all processes
    uint32_t target_pid;  // nonzero = only handles whose object is this process
    uint32_t capacity;
    uint32_t flags;
};

struct SystemHandleEntry {
    uint64_t object;
    uint32_t pid;
    uint32_t handle;
    uint32_t type_index;
    uint32_t granted_access;
    uint32_t type_name_length;
    uint32_t reserved;
    wchar_t type_name[kMaxObjectTypeChars];
};

struct HandleListOut {
    uint32_t count;
    uint32_t truncated;
    uint64_t total;
};

struct PhysicalReadIn {
    uint64_t physical_address;
    uint32_t size;
    uint32_t flags;
};

inline constexpr uint32_t kProcessActionSuspend = 1;
inline constexpr uint32_t kProcessActionResume = 2;

struct ProcessControlIn {
    uint32_t pid;
    uint32_t action;
    uint32_t flags;
    uint32_t reserved;
};

// ===========================================================================
//  附加进程与线程调试 —— kIoctlProcessAttach (19)
//
//  语义：
//    * Attach 把目标进程绑定到**当前设备句柄**（FileContext 目标缓存，EPROCESS
//      带引用保存，直到 Detach / 换目标 / 关句柄）。之后同一句柄上的
//      Read / Write / Memory / MemInfo 按该 pid 命中缓存，不再每次 PsLookup。
//    * 其余动作只作用于当前句柄已附加的目标；in.pid 必须为 0 或等于已附加 pid。
//    * 业务失败（未附加 / 目标已退出 / 线程不属于目标 / 参数越界…）写在
//      out->status（NTSTATUS）；DeviceIoControl 本身只在输入输出长度不足或
//      保留字段非 0 时失败。
//    * 拒绝 pid 0 / 4 以及关键系统进程（与注入闸门 IsCriticalSystemImage 同名单）。
//    * GetContext / SetContext 基于 PsGetContextThread / PsSetContextThread 的原生
//      x64 CONTEXT；调用期间驱动只对目标线程做单线程挂起（KeSuspendThread /
//      ZwSuspendThread），返回前恢复本次挂起，不会挂起整个进程。
//    * 调试器可以按 "ThreadSuspend → GetContext → SetContext → ThreadResume"
//      的顺序调用（线程保持挂起，无竞态）；也可直接 Get/Set，由驱动内部短暂挂起。
//    * 硬件断点：SetContext 连同 DR0-DR3 / DR6 / DR7 一起写回，DR0-DR3 只接受
//      0 或规范用户态地址；DR7 原样写回（由调用方按 x86 规则构造）。
// ===========================================================================

inline constexpr uint32_t kAttachActionAttach = 1;         // in.pid = 目标 pid
inline constexpr uint32_t kAttachActionDetach = 2;         // 解除当前句柄的附加（忽略 pid）
inline constexpr uint32_t kAttachActionQuery = 3;          // 查询当前句柄已附加目标
inline constexpr uint32_t kAttachActionThreads = 4;        // 枚举目标线程
inline constexpr uint32_t kAttachActionThreadSuspend = 5;  // in.tid
inline constexpr uint32_t kAttachActionThreadResume = 6;   // in.tid
inline constexpr uint32_t kAttachActionGetContext = 7;     // in.tid
inline constexpr uint32_t kAttachActionSetContext = 8;     // in.tid + in.context

inline constexpr uint32_t kAttachFlagAttached = 0x1;       // out.u.info.flags
inline constexpr uint32_t kAttachFlagWow64 = 0x2;

inline constexpr uint32_t kAttachContextValidGeneral = 0x1;
inline constexpr uint32_t kAttachContextValidDebug = 0x2;

inline constexpr uint32_t kMaxAttachThreads = 256;
inline constexpr uint32_t kMaxAttachPathChars = 260;
inline constexpr uint32_t kMaxAttachNameChars = 16;  // EPROCESS.ImageFileName: 15 + NUL

// SetContext 时 EFlags 只保留这些位（CF/PF/AF/ZF/SF/TF/DF/OF），IF 与保留位固定为 1；
// 其余位（IOPL / NT / VM / AC / ID 等）一律清零，避免把线程切进错误的特权状态。
inline constexpr uint64_t kAttachEFlagsWritableMask = 0x0DD5ull;
inline constexpr uint64_t kAttachEFlagsFixed = 0x0202ull;

// 紧凑线程上下文（x64）。GetContext 填全部字段并置 valid；
// SetContext 只应用：通用寄存器 + Rip/Rsp/Rbp + EFlags + DR0-DR3/DR6/DR7。
// 段选择子、调试控制之外的字段保持线程当前值，不在结构里。
struct AttachContext {
    uint64_t rax, rbx, rcx, rdx, rsi, rdi, rbp, rsp;
    uint64_t r8, r9, r10, r11, r12, r13, r14, r15;
    uint64_t rip;
    uint64_t eflags;
    uint64_t dr0, dr1, dr2, dr3, dr6, dr7;
    uint32_t cs, ss, ds, es, fs, gs;
    uint32_t valid;      // kAttachContextValid*（GetContext 回填；SetContext 忽略）
    uint32_t reserved;
};

struct ProcessAttachIn {
    uint32_t action;     // kAttachAction*
    uint32_t pid;        // Attach: 目标 pid；其余动作：0 = 当前句柄已附加目标
    uint32_t tid;        // 线程动作：目标线程 id
    uint32_t flags;      // 保留，必须为 0
    uint64_t reserved;   // 保留，必须为 0
    AttachContext context;  // SetContext 入参；其余动作忽略
};

struct AttachProcessInfo {
    uint32_t pid;
    uint32_t parent_pid;
    uint32_t arch;          // kArchX64 / kArchX86
    uint32_t is_wow64;
    uint32_t flags;         // kAttachFlag*
    uint32_t thread_count;  // 快照时刻线程数
    uint64_t peb;           // 原生 PEB
    uint64_t peb32;         // WOW64 的 32 位 PEB（非 WOW64 为 0）
    uint64_t image_base;    // 对应架构的主模块基址
    int64_t create_time;    // 进程创建时间 FILETIME（100ns，自 1601-01-01 UTC）
    char image_name[kMaxAttachNameChars];      // EPROCESS.ImageFileName（ANSI，至多 15 字符）
    wchar_t image_path[kMaxAttachPathChars];   // 完整 NT 路径（\Device\HarddiskVolumeX\...）；取不到为空串
};

struct AttachThreadEntry {
    uint32_t tid;
    uint32_t state;          // 2 = Running / 5 = Waiting（SYSTEM_THREAD_INFORMATION.ThreadState）
    uint32_t wait_reason;
    int32_t priority;
    int32_t base_priority;
    uint32_t reserved0;
    uint64_t start_address;  // 线程起始地址（系统快照 StartAddress）
    int64_t create_time;     // 线程创建时间 FILETIME
};

struct AttachThreadsSummary {
    uint32_t count;      // 实际写入 out 尾部的条目数
    uint32_t total;      // 进程线程总数（可能 > capacity）
    uint32_t capacity;   // 本次输出缓冲区可容纳的条目数
    uint32_t truncated;  // 1 = total > capacity
};

// 输出长度：Attach / Detach / Query / ThreadSuspend / ThreadResume / GetContext /
// SetContext 固定为 sizeof(ProcessAttachOut)；Threads 为
// sizeof(ProcessAttachOut) + count * sizeof(AttachThreadEntry)，条目紧跟在本结构之后。
struct ProcessAttachOut {
    int32_t status;       // 业务 NTSTATUS（0 = 成功）
    uint32_t action;      // 回填请求 action
    uint32_t pid;         // 附加中/本次附加的目标 pid；未附加为 0
    uint32_t previous_suspend_count;  // ThreadSuspend/ThreadResume 回填调用前的挂起计数
    union {
        AttachProcessInfo info;        // Attach / Query
        AttachThreadsSummary threads;  // Threads（条目数组紧跟在本结构之后）
        AttachContext context;         // GetContext / SetContext 回显
    } u;
};

static_assert(sizeof(AttachContext) == 224, "AttachContext layout changed");
static_assert(sizeof(ProcessAttachIn) == 248, "ProcessAttachIn layout changed");
static_assert(sizeof(AttachProcessInfo) == 592, "AttachProcessInfo layout changed");
static_assert(sizeof(AttachThreadEntry) == 40, "AttachThreadEntry layout changed");
static_assert(sizeof(AttachThreadsSummary) == 16, "AttachThreadsSummary layout changed");
static_assert(sizeof(ProcessAttachOut) == 608, "ProcessAttachOut layout changed");

inline constexpr uint32_t kHandleDuplicateSameAccess = 0;
inline constexpr uint32_t kHandleDuplicateRequestedAccess = 1;

struct HandleDuplicateIn {
    uint32_t source_pid;
    uint32_t source_handle;
    uint32_t desired_access;
    uint32_t flags;
};

struct HandleDuplicateOut {
    uint32_t handle;
    uint32_t reserved;
};

inline constexpr uint32_t kProtectionActionClear = 0;
inline constexpr uint32_t kProtectionActionAdd = 1;
inline constexpr uint32_t kProtectionActionRemove = 2;
inline constexpr uint32_t kProtectionActionQuery = 3;

// Default access removed from other callers when a process is protected.
// Query rights stay untouched so Task Manager / monitoring still works; only
// the mutate, inject, read-memory and terminate paths are stripped.
inline constexpr uint32_t kDefaultProtectedDenyMask =
    0x0001u |  // PROCESS_TERMINATE
    0x0002u |  // PROCESS_CREATE_THREAD
    0x0008u |  // PROCESS_VM_OPERATION
    0x0010u |  // PROCESS_VM_READ
    0x0020u |  // PROCESS_VM_WRITE
    0x0040u |  // PROCESS_DUP_HANDLE
    0x0200u |  // PROCESS_SET_INFORMATION
    0x0800u;   // PROCESS_SUSPEND_RESUME

struct ProtectionPolicyIn {
    uint32_t action;
    uint32_t pid;
    uint32_t deny_access;
    uint32_t reserved;
};

struct ProtectionPolicyOut {
    uint32_t callback_active;
    uint32_t protected_count;
    uint32_t trusted_pid;
    uint32_t reserved;
    uint64_t protected_pids[16];
};

struct StealthProcessIn {
    uint32_t pid;
    uint32_t action;     // 1 hide, 2 restore
};

struct StealthStatusOut {
    uint32_t process_hidden;
    uint32_t driver_hidden;
    uint32_t hidden_count;
    uint32_t reserved;
    uint64_t hidden_pids[16];
    // 加载后自动清理的现场（尾部追加，前面的偏移不变）：
    //   purge_done    = kPurgeDone* 位（0x4 PsLoadedModuleList / 0x8 DriverName）
    uint32_t purge_done;
    // 0 = 全部成功；非 0 见 kPurgeReason*（1 定位不到结构 / 3 表里没有自己）
    uint32_t purge_reason;
};

struct VtCapabilityOut {
    uint32_t cpu_vmx;
    uint32_t feature_control_locked;
    uint32_t vmxe_enabled;
    uint32_t ept_supported;
    uint32_t vpid_supported;
    uint32_t unrestricted_guest;
    uint32_t hypervisor_present;
    uint32_t reserved;
    uint64_t feature_control_msr;
    uint64_t primary_controls;
    uint64_t secondary_controls;
};

inline constexpr uint32_t kKernelLogEntries = 128;
inline constexpr uint32_t kKernelLogTextChars = 256;

struct KernelLogIn {
    uint32_t first_sequence;
    uint32_t capacity;
};

struct KernelLogEntry {
    uint64_t sequence;
    uint64_t system_time;
    uint32_t level;
    uint32_t length;
    char text[kKernelLogTextChars];
};

struct KernelLogOut {
    uint32_t count;
    uint32_t first_sequence;
    uint64_t next_sequence;
};

// ---- VT / CR3 ----------------------------------------------------------
// dry_run=1 builds EPT + VMCS and validates every field the CPU checks, then
// leaves VMX operation without VMLAUNCH. That is the safe way to prove the
// construction on a live box. dry_run=0 actually enters non-root.
struct VtAttachIn {
    uint32_t dry_run;
    uint32_t all_cpus;          // reserved: attach currently arms the caller's CPU
    uint32_t heartbeat_seconds; // 0 = driver default (30 s)
    uint32_t flags;
    uint64_t reserved;
};

struct VtAttachOut {
    uint32_t launched;          // 1 = VMLAUNCH succeeded
    uint32_t cpus;              // CPUs armed
    uint32_t stage;             // vt stage marker at return
    int32_t status;             // raw last-step NTSTATUS
    uint64_t ept_gib;           // physical range covered by the identity EPT
    uint64_t vmcs_physical;
    uint32_t vm_instruction_error;  // valid when VMLAUNCH / VMRESUME failed
    uint32_t reserved;
};

struct VtDetachOut {
    uint32_t detached;
    uint32_t cpus;
    uint32_t stage;
    int32_t status;
};

struct VtStatusOut {
    uint32_t active;
    uint32_t launched_cpus;
    uint32_t total_cpus;
    uint32_t boot_blocked;
    uint32_t boot_fails;
    uint32_t stage;
    uint32_t cr3_keyed;
    uint32_t reserved0;
    uint64_t exits;
    uint64_t last_exit_reason;
    uint64_t guest_cr3;
    uint64_t cr3_key;           // recovered per-boot XOR mask, 0 = plain
    uint64_t ept_gib;
};

// vt_read / vt_write take the same request shape as read/write but use the
// page-table walk + physical copy instead of a handle.
struct VtTransferIn {
    uint32_t pid;
    uint32_t size;
    uint64_t address;
    uint32_t reserved;
    uint32_t reserved2;
};

struct VtTransferOut {
    uint32_t transferred;
    int32_t status;
    uint64_t cr3;
};

struct VtCr3In {
    uint32_t pid;
    uint32_t flags;
};

struct VtCr3Out {
    uint64_t cr3;
    uint64_t stored;
    uint64_t key;
    uint32_t source;    // 0 plain, 1 keyed, 2 captured, 3 attached
    uint32_t validated;
    uint32_t pid;
    uint32_t reserved;
};

struct VtProbeOut {
    uint32_t ok;              // 1 = every pure check passed
    uint32_t vmx;
    uint32_t ept_supported;
    uint32_t vpid_supported;
    uint32_t unrestricted_guest;
    uint32_t hypervisor_present;
    uint32_t boot_blocked;
    uint32_t stage;
    uint64_t ept_gib;         // physical range covered while probing
    uint64_t ept_head;        // first PML4 entry read back from the built table
};

static_assert(sizeof(VtProbeOut) == 48, "VtProbeOut layout changed");

// Reason codes for vmx_usable == 0. Log lines and user-mode tooling share these.
inline constexpr uint32_t kVtReasonOk = 0;
inline constexpr uint32_t kVtReasonNoVmxBit = 1;        // CPUID.1:ECX[5] == 0
inline constexpr uint32_t kVtReasonNestedOff = 2;       // hypervisor present, VMX hidden
inline constexpr uint32_t kVtReasonFeatureControl = 3;  // MSR 0x3A unreadable / zero
inline constexpr uint32_t kVtReasonVmxDisabled = 4;     // locked without VMXON-outside-SMX
inline constexpr uint32_t kVtReasonNoEpt = 5;           // EPT not reported
inline constexpr uint32_t kVtReasonHypervisorOnly = 6;  // VMX bit set but VMXON refused

struct VtDiagOut {
    uint32_t vmx_usable;
    uint32_t reason;
    uint32_t leaf1_ecx;
    uint32_t leaf1_edx;
    uint32_t max_basic_leaf;
    uint32_t max_ext_leaf;
    uint32_t hypervisor_max_leaf;
    uint32_t ept_supported;
    uint32_t vpid_supported;
    uint32_t unrestricted_guest;
    uint32_t hypervisor_present;
    uint32_t reserved0;
    uint64_t feature_control;
    uint64_t vmx_basic;
    uint64_t ept_vpid_cap;
    uint64_t primary_controls;
    uint64_t secondary_controls;
    char vendor[12];    // CPUID.0x40000000 EBX/ECX/EDX, e.g. "Microsoft Hv"
    char host[4];
};

static_assert(sizeof(VtDiagOut) == 104, "VtDiagOut layout changed");

// ---- CR3 解密读写 -----------------------------------------------------
// 为什么单独再开一对读写：kIoctlVtRead 每次自己解析 CR3（候选偏移 + 校验 + 缓存），
// 调用方没有任何话语权。被保护的目标上常见两种情况它做不到：
//   1. EPROCESS 里的 CR3 被异或加密，解出来的密钥只有调用方知道；
//   2. 调用方已经自己解出 / 从别处拿到一个 CR3，希望"就用这个"读写，
//      而且不希望驱动再去碰一次 EPROCESS（那一步本身就是可被检测的动作）。
// 所以 ex 版把 CR3 和密钥都做成入参，驱动只做：解密 → 校验 → 走页表 → 物理拷贝。
inline constexpr uint32_t kVtAccessFlagResolve = 0x1;   // cr3 == 0 时按 pid 自己解析
inline constexpr uint32_t kVtAccessFlagPinned = 0x2;    // 用 pin 表里已钉住的 CR3
inline constexpr uint32_t kVtAccessFlagRequireKey = 0x4;  // 只接受解密后通过校验的结果

// 访问来源：给调用方判断"这次到底用了哪条路"，与 VtCr3Out.source 同值域。
inline constexpr uint32_t kVtAccessSourceNone = 0;

struct VtAccessIn {
    uint32_t pid;
    uint32_t size;
    uint64_t address;
    uint64_t cr3;       // 0 = 按 flags 解析（resolve / pinned）
    uint64_t key;       // 0 = 用驱动已恢复的密钥；非 0 = 用这个密钥解密 cr3
    uint32_t flags;     // kVtAccessFlag*
    uint32_t reserved;
};

// 输出区固定 40 字节，正好等于输入区长度：读方向的载荷从偏移 40 开始写，
// 永远不会踩到自己的请求（METHOD_BUFFERED 下 in/out 是同一块内存）。
struct VtAccessOut {
    uint32_t transferred;
    int32_t status;
    uint64_t cr3;       // 实际使用的页表基址（已剥 PCID、已解密）
    uint64_t stored;    // EPROCESS 里的原值（能读到才有意义）
    uint64_t key;       // 实际生效的密钥，0 = 明文
    uint32_t source;    // kVtCr3* 值域
    uint32_t validated;
};

// vt_cr3_key：显式密钥的登记与探测。被保护目标上"密钥只有一次机会"，
// 所以这里既能登记（后续所有解析共用），也能只探测一次（不改全局状态）。
inline constexpr uint32_t kVtCr3KeyGet = 0;
inline constexpr uint32_t kVtCr3KeySet = 1;
inline constexpr uint32_t kVtCr3KeyProbe = 2;     // 用 key 试解 pid 的 CR3，不写全局
inline constexpr uint32_t kVtCr3KeyForget = 3;

struct VtCr3KeyIn {
    uint32_t pid;
    uint32_t action;
    uint64_t key;
};

struct VtCr3KeyOut {
    uint64_t stored;
    uint64_t key;
    uint64_t cr3;
    uint32_t source;
    uint32_t validated;
    uint32_t keyed;      // 1 = 当前全局密钥有效
    uint32_t reserved;
};

// vt_pin_cr3：把一个校验通过的 CR3 钉住，之后 kMemModeCr3 的读写直接用它。
inline constexpr uint32_t kMaxVtPins = 16;

struct VtPinIn {
    uint32_t pid;
    uint32_t flags;      // bit0 = 解除（unpin）
    uint64_t key;
};

struct VtPinOut {
    uint64_t cr3;
    uint64_t stored;
    uint64_t key;
    uint32_t source;
    uint32_t validated;
    uint32_t pinned;     // 1 = 该 pid 现在处于钉住状态
    uint32_t count;      // 当前钉住的条目总数
};

// ---- 进程保护 + 隐藏（可多个并存） ------------------------------------
// 语义和用户态那两个 API 对齐：
//   HideProcessAdd(pid, ishi)   action=Add, hide=ishi(1 隐藏/0 只保护)
//   HideProcessSub(pid, ishi)   action=Sub, hide=ishi
// "隐藏"= 从 ActiveProcessLinks 摘链（枚举看不到），"保护"= 挂进句柄策略表，
// 别的进程再 OpenProcess 时会被剥掉 VM_*/CREATE_THREAD 等权限位。
// 两个动作互相独立：可以只保护不隐藏，也可以只隐藏不保护。
// 表是驱动全局的（不是句柄级的），所以多个进程可以同时处于这个状态；
// 进程退出时由进程通知回调把它从两张表里摘掉，不会留下悬空 PEPROCESS。
inline constexpr uint32_t kHideProcessActionAdd = 1;
inline constexpr uint32_t kHideProcessActionSub = 2;
inline constexpr uint32_t kHideProcessActionQuery = 3;
inline constexpr uint32_t kMaxHideProcessEntries = 32;

struct HideProcessIn {
    uint32_t pid;
    uint32_t action;     // kHideProcessAction*
    uint32_t hide;       // 1 = 同时隐藏（摘链）
    uint32_t reserved;
};

struct HideProcessOut {
    uint32_t count;          // 表里当前条目数
    uint32_t hidden_count;   // 其中处于"隐藏"状态的
    uint32_t protected_count;// 其中挂了句柄策略的
    int32_t status;          // 原始 NTSTATUS
    uint32_t pids[kMaxHideProcessEntries];
};

// ---- 窗口防截屏 --------------------------------------------------
// attributes 用 0x11（17）= WDA_EXCLUDEFROMCAPTURE：**用户自己看画面是正常的**，
// 而截图/录屏 API（PrintWindow / BitBlt / DXGI 复制）拿到的这块窗口是"透过"的
// （看到窗口后面的内容），不是黑块。Win10 2004+ 才有这个值。
//
// 修正：`SetWindowDisplayAffinity` 只对**调用进程自己的窗口**生效（MSDN 明确
// 写明），所以"在 GUI 进程里替目标窗口设属性"必然 0x80070005。现在改成：
//   Apply 动作由驱动把这次调用送进**窗口所属进程**执行（代码洞 thunk + 无句柄建线程），
//   驱动只在自己的进程里做，不再有跨进程 win32k 调用。
// Add/Sub 仍然只是记账（白名单），Apply 才真正落手。
inline constexpr uint32_t kWindowPolicyAdd = 1;
inline constexpr uint32_t kWindowPolicySub = 2;
inline constexpr uint32_t kWindowPolicyQuery = 3;
// 记录 + 立刻在窗口所属进程里执行一次 SetWindowDisplayAffinity。
// 这是"驱动指定"的那一步：用户态只告诉驱动哪个窗口要保护，执行发生在目标进程内。
inline constexpr uint32_t kWindowPolicyApply = 4;
inline constexpr uint32_t kMaxWindowEntries = 16;
inline constexpr uint32_t kWindowAffinityExcludeCapture = 0x11;   // 17
inline constexpr uint32_t kWindowAffinityMonitor = 0x01;          // 1（老系统，截图变黑）

struct WindowPolicyIn {
    uint64_t hwnd;
    uint32_t action;      // kWindowPolicy*
    uint32_t attributes;  // 0x11 = 排除出截图；0 = 取消
    uint32_t pid;         // 窗口所属进程；0 = 由驱动按调用方 pid 记
    uint32_t reserved;
};

struct WindowPolicyOut {
    uint32_t count;
    uint32_t accepted;          // 1 = 策略已记录
    int32_t status;             // 业务失败原因（IOCTL 本身仍返回成功）
    uint32_t applied;           // 1 = SetWindowDisplayAffinity 在目标进程里执行成功
    // 实际生效的属性。要 0x11 但目标系统不支持时会降级成 0x1（截图变黑），
    // 调用方据此决定怎么提示用户。0 = 没有执行成功。
    uint32_t applied_attributes;
    // 真正落手的进程。hwnd 归属和调用方给的 pid 不一致时驱动会自己换到属主进程，
    // 这里回填实际用的那一个（对不上时界面要能看到，不然永远查不出 lastError=5）。
    uint32_t target_pid;
    // 目标进程里 GetLastError() 的结果，用来区分参数错误和窗口策略被拒。
    uint32_t last_error;
    uint32_t reserved;          // 保持 hwnds 8 字节对齐
    uint64_t hwnds[kMaxWindowEntries];
};

// ---- 强读写 ----------------------------------------------------------
// 与普通读写的区别：不做"模式自动降级"，直接按最强的一条打，并回报实际走的路径。
//   强读：CR3 + 物理 -> 失败再退附加直拷（via=3）
//   强写：MDL 只读锁页 + 可写内核映射（force） -> 失败再退物理写（via=1）
// 用在"普通模式全失败、但调用方不想放弃"的场合（被剥句柄、页被保护）。
inline constexpr uint32_t kStrongViaPhysical = 1;
inline constexpr uint32_t kStrongViaForce = 2;
inline constexpr uint32_t kStrongViaVirtual = 3;

struct StrongTransferIn {
    uint32_t pid;
    uint32_t size;
    uint64_t address;
    uint32_t flags;       // 保留：kVtAccessFlag* 的复用位
    uint32_t reserved;
};

struct StrongTransferOut {
    uint32_t transferred;
    int32_t status;
    uint32_t via;         // kStrongVia*
    uint32_t reserved;
};

// ---- 自检（对着反作弊的视角看自己） ----------------------------------
// 反作弊扫"未背书内存"的方式很朴素：遍历 VAD，挑 Type == MEM_PRIVATE 且
// Protection 含 EXECUTE 的区间。我们的注入产物如果落在这种区间里，就是它要抓的
// 那一条。这个 opcode 用同一套判据把目标进程扫一遍，把命中的区间回报出来；
// 同时回报本驱动自己的隐藏状态，便于判断"还差哪一条"。
inline constexpr uint32_t kSelfAuditFlagExec = 0x1;      // 可执行
inline constexpr uint32_t kSelfAuditFlagPrivate = 0x2;   // MEM_PRIVATE（未背书）
inline constexpr uint32_t kSelfAuditFlagImage = 0x4;     // MEM_IMAGE（文件背书）
inline constexpr uint32_t kSelfAuditFlagMapped = 0x8;    // MEM_MAPPED
inline constexpr uint32_t kMaxSelfAuditEntries = 64;

struct SelfAuditIn {
    uint32_t pid;        // 0 = 只回报驱动自身状态，不扫目标
    uint32_t capacity;   // 期望回报的区间条数（≤ kMaxSelfAuditEntries）
    uint32_t flags;      // 保留
    uint32_t reserved;
};

struct SelfAuditEntry {
    uint64_t base;
    uint64_t size;
    uint32_t protection;   // PAGE_* 值
    uint32_t type;         // MEM_IMAGE / MEM_MAPPED / MEM_PRIVATE
    uint32_t flags;        // kSelfAuditFlag*
    uint32_t reserved;
};

struct SelfAuditOut {
    uint32_t count;             // 写回的区间条数
    uint32_t truncated;         // 1 = 还有更多没写回
    // 驱动自身状态：这些位"有值"才是被检测面。
    uint32_t driver_ldr_listed;   // 1 = 还在 PsLoadedModuleList 上（未隐藏）
    uint32_t driver_name_cleared; // 1 = DriverObject->DriverName 已抹
    uint32_t protection_active;   // 1 = ObRegisterCallbacks 已注册
    uint32_t callbacks_hidden;    // 保留：回调摘除状态（本版不做，恒 0）
    uint32_t vt_active;           // 1 = VT 已进 root
    uint32_t hidden_processes;    // 当前隐藏条数
    uint32_t private_exec_pages;  // 目标里"私有 + 可执行"的区间数（扫到多少算多少）
    // 模拟 5E/EAC 的两条最直接检查。
    uint32_t system_module_listed;   // 1 = 仍能在 ZwQuerySystemInformation 的模块表里查到我们
    uint32_t device_name_randomized; // 1 = 设备名是随机生成的（不是 Veil 这种可拉黑名字）
    int32_t status;
    SelfAuditEntry entries[kMaxSelfAuditEntries];
};

// ---- EPT 执行 hook 的控制面 -------------------------------------------
inline constexpr uint32_t kVtHookOpArm = 0;
inline constexpr uint32_t kVtHookOpClear = 1;
inline constexpr uint32_t kVtHookOpQuery = 2;
inline constexpr uint32_t kVtHookOpClearAll = 3;

// 只命中一次就自动把 X 位还回去并释放槽位。模式 7 的注入必须是这个语义：
// stub 用 jmp [mem] 回到被打断的指令，那次取指必须真的执行，不能第二次进 stub。
inline constexpr uint32_t kVtHookFlagOneShot = 0x1;

struct VtHookIn {
    uint32_t pid;       // 谁的页表：hook 只在这个 CR3 下生效
    uint32_t op;        // kVtHookOp*
    uint32_t slot;      // query / clear 用
    uint32_t mode;      // kVtHookMode*
    uint64_t va;        // 要 hook 的线性地址
    uint64_t stub_va;   // 命中后跳到哪里（0 = 驱动内置 stub）
    uint64_t stack_va;  // 非 0 时把 GUEST_RSP 换成它（用户 stub 一般留 0）
    uint64_t reg_value; // kVtHookModeForceReg 用
    uint32_t bytes;     // 命中区间大小（至少 1）
    uint32_t reg_index;
    uint32_t flags;     // kVtHookFlag*
    uint32_t reserved;
};

struct VtHookOut {
    uint32_t slot;
    int32_t status;
    uint64_t gpa;       // 被清掉 X 位的客户机物理页
    uint64_t stub_va;
    uint64_t target_va;
    uint32_t hits;
    uint32_t mode;
    uint32_t owner_pid;
    uint32_t armed;
};

static_assert(sizeof(VtAttachIn) == 24, "VtAttachIn layout changed");
static_assert(sizeof(VtAttachOut) == 40, "VtAttachOut layout changed");
static_assert(sizeof(VtDetachOut) == 16, "VtDetachOut layout changed");
static_assert(sizeof(VtStatusOut) == 72, "VtStatusOut layout changed");
static_assert(sizeof(VtTransferIn) == 24, "VtTransferIn layout changed");
static_assert(sizeof(VtTransferOut) == 16, "VtTransferOut layout changed");
static_assert(sizeof(VtCr3In) == 8, "VtCr3In layout changed");
static_assert(sizeof(VtCr3Out) == 40, "VtCr3Out layout changed");
static_assert(sizeof(VtAccessIn) == 40, "VtAccessIn layout changed");
static_assert(sizeof(VtAccessOut) == 40, "VtAccessOut layout changed");
static_assert(sizeof(VtCr3KeyIn) == 16, "VtCr3KeyIn layout changed");
static_assert(sizeof(VtCr3KeyOut) == 40, "VtCr3KeyOut layout changed");
static_assert(sizeof(VtPinIn) == 16, "VtPinIn layout changed");
static_assert(sizeof(VtPinOut) == 40, "VtPinOut layout changed");
static_assert(sizeof(VtHookIn) == 64, "VtHookIn layout changed");
static_assert(sizeof(VtHookOut) == 48, "VtHookOut layout changed");
static_assert(sizeof(HideProcessIn) == 16, "HideProcessIn layout changed");
static_assert(sizeof(HideProcessOut) == 144, "HideProcessOut layout changed");
static_assert(sizeof(WindowPolicyIn) == 24, "WindowPolicyIn layout changed");
static_assert(sizeof(WindowPolicyOut) == 160, "WindowPolicyOut layout changed");
static_assert(sizeof(StrongTransferIn) == 24, "StrongTransferIn layout changed");
static_assert(sizeof(StrongTransferOut) == 16, "StrongTransferOut layout changed");
static_assert(sizeof(SelfAuditIn) == 16, "SelfAuditIn layout changed");
static_assert(sizeof(SelfAuditEntry) == 32, "SelfAuditEntry layout changed");
static_assert(sizeof(SelfAuditOut) == 48 + 64 * 32, "SelfAuditOut layout changed");

static_assert(sizeof(SystemModuleEntry) == 552, "SystemModuleEntry layout changed");
static_assert(sizeof(SystemModuleListOut) == 16, "SystemModuleListOut layout changed");
static_assert(sizeof(HandleListIn) == 16, "HandleListIn layout changed");
static_assert(sizeof(SystemHandleEntry) == 160, "SystemHandleEntry layout changed");
static_assert(sizeof(HandleListOut) == 16, "HandleListOut layout changed");
static_assert(sizeof(PhysicalReadIn) == 16, "PhysicalReadIn layout changed");
static_assert(sizeof(ProcessControlIn) == 16, "ProcessControlIn layout changed");
static_assert(sizeof(HandleDuplicateIn) == 16, "HandleDuplicateIn layout changed");
static_assert(sizeof(HandleDuplicateOut) == 8, "HandleDuplicateOut layout changed");
static_assert(sizeof(ProtectionPolicyIn) == 16, "ProtectionPolicyIn layout changed");
static_assert(sizeof(ProtectionPolicyOut) == 144, "ProtectionPolicyOut layout changed");
static_assert(sizeof(StealthProcessIn) == 8, "StealthProcessIn layout changed");
// 144 = 4*4 + 16*8（原布局）；152 = 追加 purge_done / purge_reason 之后（按 8 字节对齐）。
static_assert(sizeof(StealthStatusOut) == 152, "StealthStatusOut layout changed");
static_assert(sizeof(VtCapabilityOut) == 56, "VtCapabilityOut layout changed");
static_assert(sizeof(KernelLogEntry) == 280, "KernelLogEntry layout changed");
static_assert(sizeof(KernelLogOut) == 16, "KernelLogOut layout changed");

static_assert(sizeof(InjectOut) == 176, "InjectOut layout changed");
static_assert(sizeof(HiddenProcessEntry) == 40, "HiddenProcessEntry layout changed");
static_assert(sizeof(ProtectedWindowEntry) == 16, "ProtectedWindowEntry layout changed");
static_assert(sizeof(ListQueryIn) == 8, "ListQueryIn layout changed");
static_assert(sizeof(DeleteFileIn) == 528, "DeleteFileIn layout changed");
static_assert(sizeof(DeleteFileOut) == 16, "DeleteFileOut layout changed");

static_assert(sizeof(MdlAllocOut) == 24, "MdlAllocOut layout changed");
static_assert(sizeof(MdlFreeIn) == 16, "MdlFreeIn layout changed");
static_assert(sizeof(LockFileIn) == 528, "LockFileIn layout changed");
static_assert(sizeof(LockFileOut) == 16, "LockFileOut layout changed");

// ===========================================================================
//  合并命令的请求 / 响应结构（v70）
//
//  一族一条命令，用 action / op 区分原语，小差异用 flags 位表达。
//  响应结构里 status 一律是"业务结果"（0 = 成功），IOCTL 本身成功不代表业务成功。
// ===========================================================================

// ---- Memory（3）：protect / alloc / free / mdl-alloc / mdl-free -----------
inline constexpr uint32_t kMemActionProtect = 1;
inline constexpr uint32_t kMemActionAlloc = 2;
inline constexpr uint32_t kMemActionFree = 3;
inline constexpr uint32_t kMemActionMdlAlloc = 4;
inline constexpr uint32_t kMemActionMdlFree = 5;

struct MemoryIn {
    uint32_t action;      // kMemAction*
    uint32_t pid;
    uint64_t address;     // protect 起点 / free 目标 / mdl-free 目标
    uint64_t size;
    uint64_t hint;        // alloc 期望地址，0 = 由系统挑
    uint32_t protect;     // PAGE_*（protect / alloc / mdl-alloc）
    uint32_t alloc_type;  // MEM_COMMIT | MEM_RESERVE
    uint32_t method;      // alloc: 0 普通 / 1 Section / 2 连续提交 / 3 物理内存 / 4 锁页池
    uint32_t free_type;   // free: MEM_RELEASE / MEM_DECOMMIT
    uint32_t slot;        // mdl-free 槽位（0xFFFFFFFF = 按地址匹配）
    uint32_t reserved;
};

struct MemoryOut {
    uint64_t address;      // alloc / mdl-alloc 得到的地址
    uint64_t region_size;
    uint32_t old_protect;  // protect 的旧属性
    uint32_t slot;         // mdl-alloc 槽位
    uint32_t method;       // 实际生效的 alloc 方式
    int32_t status;
};

// ---- TransferStrong（4）：强读 / 强写 -------------------------------------
// 前 24 字节刻意与原 StrongTransferIn 同布局，写方向的载荷仍然紧跟其后。
inline constexpr uint32_t kTransferRead = 1;
inline constexpr uint32_t kTransferWrite = 2;

struct TransferStrongIn {
    uint32_t pid;
    uint32_t size;
    uint64_t address;
    uint32_t action;      // kTransferRead / kTransferWrite
    uint32_t reserved;
};
// 输出 = StrongTransferOut（读方向载荷紧随其后）

// ---- ProcessHide（10）：隐藏 / 防枚举（句柄策略）/ 查询 -------------------
inline constexpr uint32_t kProcHideActionAdd = 1;
inline constexpr uint32_t kProcHideActionSub = 2;
inline constexpr uint32_t kProcHideActionQuery = 3;

// 一条记录可以只要其中一项能力：
inline constexpr uint32_t kProcHideFlagList = 0x1;    // 从 ActiveProcessLinks 摘链（隐藏）
inline constexpr uint32_t kProcHideFlagHandles = 0x2; // 挂句柄策略（防枚举 / 防读写 / 防结束）

struct ProcessHideIn {
    uint32_t action;      // kProcHideAction*
    uint32_t pid;
    uint32_t flags;       // kProcHideFlag*，0 = 两个都开
    uint32_t deny_access; // 0 = 用默认掩码（VM_READ/WRITE/CREATE_THREAD/TERMINATE…）
};

struct ProcessHideEntry {
    uint32_t pid;
    uint32_t flags;       // bit0 已摘链 / bit1 句柄策略生效
    char image[32];
};

struct ProcessHideOut {
    uint32_t count;       // 本次写回条数
    uint32_t total;       // 表内总条数（可能 > capacity）
    int32_t status;
    uint32_t reserved;
};
// 输出 = ProcessHideOut + ProcessHideEntry[count]

// ---- WindowGuard（25）：反截图 / 防枚举 / 钩子 ----------------------------
inline constexpr uint32_t kWinActAdd = 1;         // 加入保护（按 flags 决定开哪些能力）
inline constexpr uint32_t kWinActSub = 2;         // 移除
inline constexpr uint32_t kWinActQuery = 3;       // 列表
inline constexpr uint32_t kWinActClear = 4;       // 清空
inline constexpr uint32_t kWinActHookStart = 5;   // 装防枚举钩子（需要 gui_pid）
inline constexpr uint32_t kWinActHookStop = 6;    // 拆钩子（卸载前必须）
inline constexpr uint32_t kWinActHookQuery = 7;   // 钩子状态
inline constexpr uint32_t kWinActAntiShot = 8;    // 直接对单个 hwnd 设反截图

inline constexpr uint32_t kWinGuardEnumHide = 0x1;    // 窗口不参与枚举（标题/类名/DC 一并隐藏）
inline constexpr uint32_t kWinGuardAntiCapture = 0x2; // SetWindowDisplayAffinity（排除捕获）
inline constexpr uint32_t kWinGuardSprite = 0x4;      // win32k greProtectSpriteContent（更底层）

struct WindowGuardIn {
    uint32_t action;      // kWinAct*
    uint32_t flags;       // kWinGuard*，Add / AntiShot 时说明要开哪些
    uint32_t pid;         // 目标进程（Add 按进程过滤时用；0 = 不限）
    uint32_t thread_id;   // 目标线程（0 = 不限）
    uint64_t hwnd;        // 目标窗口（0 = 不限）
    uint32_t attributes;  // 反截图属性：0x11 排除捕获 / 0x1 变黑
    uint32_t gui_pid;     // HookStart 用来把 win32k 映射进来的 GUI 进程（0 = 调用方自己）
};

struct WindowGuardEntry {
    uint32_t kind;        // 1 防枚举项 / 2 反截图项
    uint32_t pid;
    uint32_t thread_id;
    uint32_t attributes;
    uint64_t hwnd;
};

struct WindowGuardOut {
    uint32_t count;
    uint32_t total;
    uint32_t hook_active;
    uint32_t hook_functions;
    uint32_t applied;     // AntiShot / Add 时真的有窗口被设置
    int32_t status;
    uint32_t reserved;
};
// 输出 = WindowGuardOut + WindowGuardEntry[count]

// ---- Stealth（40）：驱动自身隐藏 / 状态 -----------------------------------
inline constexpr uint32_t kStealthActionHideDriver = 1;
inline constexpr uint32_t kStealthActionQuery = 2;

struct StealthIn {
    uint32_t action;      // kStealthAction*
    uint32_t reserved;
};
// 输出 = StealthStatusOut

// ---- File（47）：占用 / 解除 / 强删 ---------------------------------------
inline constexpr uint32_t kFileActionLock = 1;
inline constexpr uint32_t kFileActionUnlockAll = 2;
inline constexpr uint32_t kFileActionDelete = 3;

struct FileIn {
    uint32_t action;      // kFileAction*
    uint32_t length;      // path 有效字符数（不含结尾 0）
    uint32_t flags;       // delete: bit0 = 只探测不真删
    uint32_t reserved;
    wchar_t path[kMaxLockPathChars];
};

struct FileOut {
    uint32_t deleted;     // delete: 1 = 已删
    int32_t status;
    uint32_t via;         // delete: 1 POSIX / 2 老接口
    uint32_t index;       // lock: 分配到的槽位
    uint32_t count;       // lock: 该句柄当前占用文件数
};

// ---- Vt（50）：VT / CR3 控制面 -------------------------------------------
inline constexpr uint32_t kVtOpCapability = 1;
inline constexpr uint32_t kVtOpAttach = 2;
inline constexpr uint32_t kVtOpDetach = 3;
inline constexpr uint32_t kVtOpStatus = 4;
inline constexpr uint32_t kVtOpProbe = 5;
inline constexpr uint32_t kVtOpDiag = 6;
inline constexpr uint32_t kVtOpRead = 7;
inline constexpr uint32_t kVtOpWrite = 8;
inline constexpr uint32_t kVtOpCr3 = 9;
inline constexpr uint32_t kVtOpReadEx = 10;
inline constexpr uint32_t kVtOpWriteEx = 11;
inline constexpr uint32_t kVtOpCr3Key = 12;
inline constexpr uint32_t kVtOpPin = 13;
inline constexpr uint32_t kVtOpHook = 14;

struct VtIn {
    uint32_t op;              // kVtOp*
    uint32_t pid;
    uint64_t address;
    uint64_t cr3;
    uint64_t key;
    uint32_t size;
    uint32_t flags;           // readEx/writeEx 用 kVtAccessFlag*；pin 用 bit0=解除
    uint32_t action;          // cr3Key: kVtCr3Key*
    uint32_t slot;            // hook: query / clear 用
    uint64_t va;              // hook
    uint64_t stub_va;         // hook
    uint64_t stack_va;        // hook
    uint64_t reg_value;       // hook
    uint32_t bytes;           // hook
    uint32_t reg_index;       // hook
    uint32_t mode;            // hook: kVtHookMode*
    uint32_t dry_run;         // attach
    uint32_t heartbeat_seconds;
    uint32_t reserved;
    // 读方向的输出载荷紧跟在本结构之后（VtOut::u.transfer / access 里的长度为准）
};

struct VtOut {
    int32_t status;
    uint32_t op;              // 回填请求里的 op，便于对照
    union {
        VtCapabilityOut capability;
        VtAttachOut attach;
        VtDetachOut detach;
        VtStatusOut statusInfo;
        VtProbeOut probe;
        VtDiagOut diag;
        VtCr3Out cr3;
        VtCr3KeyOut cr3Key;
        VtPinOut pin;
        VtHookOut hook;
        VtTransferOut transfer;
        VtAccessOut access;
    } u;
};
#pragma pack(pop)

}  // namespace veilipc
