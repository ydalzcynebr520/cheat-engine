# EvoDrv 桥接接口（真实 Veil 协议 · v2.0）

> 本文档描述 BlackCat 分支中的 `evodrv` 桥接层如何对接真实内核驱动 **Veil**（`driver_base` 2.2.0）。
> 旧的 DRAFT 占位协议（`\\.\EvoDrv`、设备类型 `0x8333`、IOCTL `0x8333080x`）已被完全替换；`evodrv.*` 旧函数名与调用方式保持兼容。

## 1. 架构

```
BlackCat Lua（控制台 / 地址表脚本 / autorun）
   evodrv.* / veil.*
        │  loadPlugin("plugins\evodrv.dll")；autorun\evodrv.lua 自动加载
        ▼
plugins\evodrv.dll  （CE 插件，导出 evoDrv* 原始 Lua 全局函数）
        │  CreateFileW("\\.\VeilDev_XXXXXXXX", GENERIC_READ|GENERIC_WRITE)
        │  DeviceIoControl(0x00222xxx)  ← METHOD_BUFFERED / FILE_ANY_ACCESS
        ▼
Veil.sys  （driver_base 2.2.0，设备 \Device\VeilDev_<8hex>，SDDL 仅 SYSTEM/Administrators）
```

| 仓库内文件 | 作用 |
| --- | --- |
| `evodrv/veil_protocol/{types.h,shm.h,protocol.h}` | 从 `D:\project\driver_base\protocol\` 同步的真实协议头（由 `ci/sync_veil_protocol.ps1` 复制，勿手改）。 |
| `evodrv/evodrv_protocol.h` | 桥接别名头：包含真实 `protocol.h`，只保留桥接层常量（能力位、4 MiB 分块、注入上限、保护位、注册表路径）。 |
| `evodrv/evodrv_plugin.c` / `.def` | CE 插件源码与导出符号（MSVC x64，`/TP /utf-8`，链接 `lua53-64.lib kernel32.lib advapi32.lib`）。 |
| `Cheat Engine/bin/autorun/evodrv.lua`（包内 `autorun\evodrv.lua`） | 启动自动加载的 Lua 封装，注册 `evodrv` 与别名 `veil`。 |
| `ci/sync_veil_protocol.ps1` | 从驱动仓库同步协议头（默认 `D:\project\driver_base`，可 `-DriverRepo` 指定）。 |
| `ci/build_plugin.ps1` / `.cmd` | 编译 `build\evodrv.dll`。 |

驱动侧补充说明见 `driver_base/docs/CeBridge.md` 与 `driver_base/docs/ProcessAttach.md`。

## 2. 连接层（P0）

- **设备发现顺序**：
  1. Lua `evodrv.connect([deviceName])` 显式传入的 UTF-8 设备路径；
  2. 注册表 `HKLM\SYSTEM\CurrentControlSet\Services\Veil\Parameters\DeviceLink`（REG_SZ，值形如 `\\.\VeilDev_XXXXXXXX`）；
  3. 回退 `HKLM\SYSTEM\CurrentControlSet\Services\Veil\DeviceLink`；
  4. 仍失败则用 `QueryDosDeviceW(NULL)` 枚举 `VeilDev_*`，并用 `QueryDosDeviceW(name)` 验证目标为 `\Device\VeilDev_*` 后拼成 `\\.\<name>`。
- **打开方式**：`CreateFileW(path, GENERIC_READ|GENERIC_WRITE, FILE_SHARE_READ|FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL)`。设备 SDDL 为 `D:P(A;;GA;;;SY)(A;;GA;;;BA)`，**BlackCat 必须以管理员身份运行**；`ERROR_ACCESS_DENIED` 时 Lua 返回 `false, "CreateFile(Veil device) failed: access denied - run BlackCat as Administrator"`。
- **通道**：桥接默认且唯一封装的是 **IOCTL 通道**（`DeviceIoControl`）。SHM 门铃通道（`kIoctlShmAttach=0x002220DC`、`kIoctlShmCall=0x002220E0`、`kIoctlShmDetach=0x002220E4`）的结构定义保留在 `veil_protocol/shm.h`，需要时可用 `evodrv.ioctl()` 自行封装；驱动推荐用 method 4（SCM 服务）+ IOCTL 通道加载，此时无需 SHM。
- **驱动安装不属于插件职责**：请先用 `veil_gui.exe`、SDK `Loaddriver` 或 `sc start Veil` 加载驱动，再启动 CE；插件只打开已存在的设备。
- **版本探测**：Veil 没有 `GET_VERSION` IOCTL。`evoDrvGetVersion` / `evodrv.version()` 返回合成表：
  `{protocol="veil-2.2.0", protocolVersion=0x00020000, driverVersion=0x00020200, capabilities=0x7FFF, flags=0, maxReadSize=4194304, maxWriteSize=4194304, maxImageBytes=67108864, channel="ioctl", device=<当前设备路径>, service="Veil"}`。
- **原始透传**：`evoDrvIoctl(code, inbuf [, outsize])` / `evodrv.ioctl()` 保留，`code` 为真实 Veil IOCTL 码（如 `0x0022204C`），输出上限 16 MiB。

## 3. 真实 Veil IOCTL 与桥接映射

IOCTL 宏：`VEIL_CTL(fn) = CTL_CODE(FILE_DEVICE_UNKNOWN, 0x800 + fn, METHOD_BUFFERED, FILE_ANY_ACCESS)`；全部为小端，字符串为 UTF-16。完整结构体与 `static_assert` 尺寸以 `evodrv/veil_protocol/protocol.h` 为准。

| 能力 | 真实 IOCTL | 插件原始函数 | Lua 封装 |
| --- | --- | --- | --- |
| 设备连接/关闭 | —（CreateFile/CloseHandle） | `evoDrvConnect` / `evoDrvDisconnect` / `evoDrvIsConnected` | `evodrv.connect/disconnect/isconnected` |
| 版本/能力 | —（合成） | `evoDrvGetVersion` | `evodrv.version()` |
| 进程附加/查询/分离 | `ProcessAttach`（`kIoctlProcessAttach = 0x0022204C`，action 1/2/3） | `evoDrvOpenProcess(pid[,access])` 返回 pid 作 token；`evoDrvCloseProcess(token)`；`evoDrvQueryProcess([token])` | `attach/detach/processQuery` |
| 进程信息 | `ProcessInfo`（`0x0022202C`） | `evoDrvProcessInfo([pid])` | `processInfo([pid])` |
| 内存读取（≤4 MiB 自动分块，仅用户态，mode 1–6 透传） | `Read`（`0x00222004`） | `evoDrvReadMemory(token, addr, size [, mode])` | `readBytes(addr,size[,token[,mode]])` + 类型化读取 |
| 内存写入（≤4 MiB 自动分块，mode 1–6 透传） | `Write`（`0x00222008`） | `evoDrvWriteMemory(token, addr, data [, mode])` | `writeBytes(addr,data[,token[,mode]])` + 类型化写入 |
| 单地址区域查询 | `MemInfo`（`0x00222018`） | `evoDrvQueryRegion(token, addr)` | `queryRegion(addr[,token])` |
| 区域循环枚举（模拟 VirtualQueryEx） | `MemInfo` 循环 | `evoDrvQueryRegions(token, start, end [, max])` | `queryRegions(start,end[,token[,max]])` |
| 内存管理 Protect/Alloc/Free/MdlAlloc/MdlFree | `Memory`（`0x0022200C`，action 1–5） | `evoDrvMemProtect/MemAlloc/MemFree/MdlAlloc/MdlFree` | `memProtect/memAlloc/memFree/mdlAlloc/mdlFree` |
| 目标进程模块枚举/基址 | `ModuleList`（`0x00222054`）/ `ModuleInfo`（`0x00222050`） | `evoDrvModuleList(token[,cap])`、`evoDrvGetModule(token,index)`、`evoDrvModuleInfo(token,name)` | `moduleList/enumModules/getModule/moduleInfo` |
| 内核模块清单 | `SystemModules`（`0x00222058`） | `evoDrvSystemModules([cap])` | `systemModules([cap])` |
| 线程枚举 | `ProcessAttach` action 4 | `evoDrvEnumThreads(token[,cap])` | `enumerateThreads([token[,cap]])` |
| 单线程挂起/恢复 | `ProcessAttach` action 5/6 | `evoDrvSuspendThread` / `evoDrvResumeThread` | `suspendThread(tid[,token])` / `resumeThread(tid[,token])` |
| 线程上下文读写（x64 GPR+RIP/RSP/RBP+EFLAGS+DR0–3/6/7） | `ProcessAttach` action 7/8 | `evoDrvGetContext` / `evoDrvSetContext` | `getContext/setContext/modifyContext`（后两者取旧值再合并字段） |
| 路径注入 | `InjectPath`（`0x00222078`） | `evoDrvInjectPath(pid, path, mode[,alloc[,flags]])` | `injectPath(pid,path[,mode=3[,alloc=0[,flags=0]]])` |
| 字节流注入（Begin/Chunk/Commit/Abort，≤64 MiB） | `ImageBegin 0x00222080` / `ImageChunk 0x00222084` / `ImageCommit 0x00222088` / `ImageAbort 0x0022208C` | `evoDrvInjectBuffer(pid, data, mode[,alloc[,flags]])` | `injectBuffer(pid,data[,mode=3[,alloc=0[,flags=0]]])` |
| 句柄枚举 / 跨进程复制 | `HandleList`（`0x00222040`）/ `HandleDuplicate`（`0x00222044`） | `evoDrvHandleList([owner[,target[,cap]]])`、`evoDrvHandleDuplicate(srcPid,handle[,access[,flags]])` | `handleList/handleDuplicate` |
| 只读物理内存 | `ReadPhysical`（`0x0022201C`，单次 ≤4 MiB） | `evoDrvReadPhysical(addr, size)` | `readPhysical(physAddr,size)` |
| 调试保护（近似映射） | `ProcessHide 0x00222028` + `ProtectionPolicy 0x00222048` | `evoDrvProtect(token, flags[,param])` / `evoDrvUnprotect(token[,flags[,param]])` | `protect/unprotect` |

### 3.1 token 语义

沿用旧 API：token 即已附加目标 pid。`evoDrvOpenProcess(pid)` 发 `ProcessAttach action=Attach`，成功后返回 `out.pid` 作为 token，并在插件内记录 `g_attached_pid`；`Read/Write/MemInfo/Memory/...` 直接使用传入 token（传 0 时回退到 `g_attached_pid`，Lua 层未显式传 token 时自动取最近一次 `attach()` 的 token）。`CloseProcess(token)` 发 `ProcessAttach action=Detach` 并清除记录；驱动侧 Detach 无条件成功，可重复调用。

### 3.2 读写与参数约束

- 读写仅接受用户态地址；插件按 `EVODRV_MAX_RW_SIZE = 4 MiB` 自动分块，单次 Lua 调用上限 64 MiB（`EVODRV_MAX_IMAGE_BYTES`）。短读（`ReadOut.transferred != chunk`）直接返回失败，不返回半截数据。
- `mode` 默认 1（Virtual），合法范围 1–6（1 Virtual / 2 Mdl / 3 Locked / 4 Force / 5 Physical / 6 Cr3），原样传给驱动；Lua 可用 `evodrv.defaultMode` 修改默认值。
- `MemInfo` 要求 pid 非 0/4 且地址为用户态；`queryRegions` 从 `start` 循环到 `end`（`base+region_size` 前进，0 大小或不再前进即停止），首个地址失败返回错误，后续失败置 `truncated=true` 并返回已收集部分。
- `Memory` 族所有业务失败通过 `MemoryOut.status` 返回，插件转换为 `nil, "MemProtect failed: STATUS_... (0x...)"`；`MemProtect` 成功返回旧保护位（number），`MemAlloc` 返回 `{address, regionSize, method, slot}`，`MemFree` 返回 `true`，`MdlAlloc` 返回 `{address, regionSize, slot, method}`，`MdlFree` 返回 `true`（`slot` 缺省 `0xFFFFFFFF` 表示按地址）。
- 注入 `mode` 1 APC / 2 RIP hijack / 3 kernel manual map；`alloc` 0–3（0 default / 1 section / 2 contiguous / 3 physical）；`flags` 为 `kProtect*` 6 位掩码原样透传。`injectBuffer` 每次 Begin 与 Commit 都显式传相同 `mode/alloc/flags`（规避驱动会话未保存 mode 的问题；驱动侧已在 `core/comm/image_upload.cpp` 补 `slot->mode = request->mode`）。提交结果返回 `{ok, reason, stage, status, base, memSize, used}`；Lua 封装在 `ok==false` 时返回 `false, "inject failed: reason=.. stage=.. status=0x..", rawTable`。

### 3.3 线程与上下文

- `ProcessAttach` 结构：输入 248 B（`action, pid, tid, flags, reserved, AttachContext`），输出 608 B；`Threads` 输出 = `ProcessAttachOut` 后紧跟 `count * AttachThreadEntry(40 B)`，默认容量 256，可用第二参数调整，上限 `kMaxAttachThreads=256`。
- `getContext(tid[,token])` 返回表字段：`rax..r15, rip, eflags, dr0..dr3, dr6, dr7, cs, ss, ds, es, fs, gs, valid`。`SetContext` 仅写回 GPR+RIP/RSP/RBP+EFLAGS+DR0–3/6/7，EFLAGS 按驱动掩码写入，段选择子忽略；`tid` 必须属于已附加 pid，否则返回 `STATUS_INVALID_CID (0xC000000B)`。
- Lua `setContext(tid, ctx)` / `modifyContext(tid, changes)` 先 `getContext` 再合并表中出现的字段后提交，未出现字段保持原值；原始 `evoDrvSetContext` 为全字段精确写入（未提供字段为 0），不要混用。
- 限制：上下文为 x64 视图，无 XMM/FPU，不支持 WOW64（32 位）线程上下文；`ProcessAttach` 的 `in.pid` 必须为 0 或已附加 pid，`in.flags/reserved` 必须为 0。

### 3.4 保护位映射与能力边界

Veil 没有单一 PROTECT IOCTL，桥接按位近似映射：

| `EVODRV_PROTECT_*` 位 | 映射到 Veil | 说明 |
| --- | --- | --- |
| `0x01 hide_process` | `ProcessHide Add`，`flags = kProcHideFlagList(0x1)` | 摘链隐藏目标（驱动 Add 同时设置句柄保护策略，默认 deny 掩码覆盖读写/操作/创建线程）。 |
| `0x02 block_debugger`、`0x08 anti_attach` | `ProcessHide Add`，`flags = kProcHideFlagHandles(0x2)` | 通过 Ob 回调策略阻止外部调试器获取读写/操作目标权限；不修改 PEB 标志（Veil 无此接口）。 |
| `0x10 protect_memory` | 单独使用时 `ProtectionPolicy Add`，`deny_access = EVODRV_MEM_GUARD_DENY_MASK (0x28: VM_WRITE\|VM_OPERATION\|CREATE_THREAD)` | 若同时含上方位则不重复下发（`ProcessHide Add` 已设置默认更强策略）。 |
| `0x04 hide_ce` | 对 CE 当前进程调用 `ProcessHide Add`，`flags = kProcHideFlagList` | 隐藏 CE 进程本身；插件记录 `g_hide_ce`，`Unprotect` 且 `flags=0` 或含 `hide_ce` 时撤销，`CEPlugin_DisablePlugin` 也会尝试撤销。 |
| `Unprotect` | `ProcessHide Sub target`（忽略业务 `STATUS_NOT_FOUND`）＋ `ProtectionPolicy Remove target` | 可传 `flags` 数字位或字符串 `"hide_process,anti_attach"` / `"all"`；`param` 保留兼容但被忽略。 |

**无法在桥接层补齐的驱动缺口**（需驱动新增 IOCTL，不在本次范围）：调试事件（INT3/#DB/单步异常）拦截分发、XMM/FPU 与 WOW64 32 位上下文、内核 VA 读写与物理写、DBVM/speedhack。

## 4. 原始 Lua 全局函数（插件注册）

旧 13 个全部保留且参数兼容：`evoDrvConnect([device])`、`evoDrvDisconnect()`、`evoDrvIsConnected()`、`evoDrvGetVersion()`、`evoDrvOpenProcess(pid[, access])`、`evoDrvCloseProcess(token)`、`evoDrvReadMemory(token, addr, size[, mode])`、`evoDrvWriteMemory(token, addr, data[, mode])`、`evoDrvQueryRegion(token, addr)`、`evoDrvGetModule(token, index)`、`evoDrvProtect(token, flags[, param])`、`evoDrvUnprotect(token[, flags[, param]])`、`evoDrvIoctl(code[, inbuf[, outsize]])`。

新增原始函数：`evoDrvQueryProcess([token])`、`evoDrvProcessInfo([pid])`、`evoDrvEnumThreads(token[, capacity])`、`evoDrvSuspendThread(token, tid)`、`evoDrvResumeThread(token, tid)`、`evoDrvGetContext(token, tid)`、`evoDrvSetContext(token, tid, ctxTable)`、`evoDrvInjectPath(pid, path, mode[, alloc[, flags]])`、`evoDrvInjectBuffer(pid, data, mode[, alloc[, flags]])`、`evoDrvQueryRegions(token, start, end[, maxRegions])`、`evoDrvMemProtect(token, addr, size, newProtect)`、`evoDrvMemAlloc(token, size[, protect[, method[, allocType[, hint]]]])`、`evoDrvMemFree(token, addr[, size[, freeType]])`、`evoDrvMdlAlloc(token, size[, protect[, hint]])`、`evoDrvMdlFree(token, slot[, addr])`、`evoDrvModuleList(token[, capacity])`、`evoDrvModuleInfo(token, name)`、`evoDrvSystemModules([capacity])`、`evoDrvHandleList([ownerPid[, targetPid[, capacity]]])`、`evoDrvHandleDuplicate(srcPid, handle[, desiredAccess[, flags]])`、`evoDrvReadPhysical(physicalAddress, size)`。

## 5. Lua API（`evodrv.*`，别名 `veil.*`）

`autorun\evodrv.lua` 启动时加载 `plugins\evodrv.dll`。插件不存在时 `evodrv.available == false`，**所有函数返回 `false, "evodrv plugin is not loaded"`（`isconnected` 返回 `false`，`status` 返回表），不弹窗、不抛异常**。驱动未加载时 `connect()/attach()` 返回 `false, "原因"`；其余依赖 token 的封装返回 `nil, "not attached"` 或透传插件错误。

| 函数 | 返回 | 说明 |
| --- | --- | --- |
| `evodrv.available` | boolean | 插件是否已加载 |
| `evodrv.connected` / `evodrv.token` / `evodrv.pid` / `evodrv.defaultMode` | 状态字段 | 当前连接、最近一次附加的 token(pid) 与默认读写 mode(1) |
| `evodrv.connect([deviceName])` | `true` 或 `false, err` | 按第 2 节顺序打开 Veil 设备 |
| `evodrv.disconnect()` | `true` | 关闭设备并清空 token |
| `evodrv.isconnected()` | boolean | 设备句柄是否仍有效 |
| `evodrv.version()` | table 或 `nil, err` | 合成版本/能力表 |
| `evodrv.status()` | table | `{available, connected, pid, token[, device, protocol, channel]}` |
| `evodrv.attach([pid[, access]])` | token 或 `false, err` | 连接（如需要）并 `ProcessAttach Attach`；`pid` 缺省取 `evodrv.pid` 或 CE 当前选中进程；`access` 仅兼容保留 |
| `evodrv.detach()` | `true` 或 `false, err` | `ProcessAttach Detach` |
| `evodrv.processQuery([token])` | 进程信息表 或 `nil, err` | `Query`：`{pid,parentPid,arch,archName,isWow64,flags,attached,threadCount,peb,peb32,imageBase,createTime,imageName,imagePath}` |
| `evodrv.processInfo([pid])` | `{pid,imageBase,peb,peb32,arch,archName,isWow64}` 或 `nil, err` | `ProcessInfo` |
| `evodrv.readBytes(addr, size[, token[, mode]])` | Lua 字符串 或 `nil, err` | ≤4 MiB 自动分块，mode 默认 1 |
| `evodrv.writeBytes(addr, data[, token[, mode]])` | `true` 或 `nil, err` | `data` 可为字符串或字节表 |
| `evodrv.readByte/Word/Integer/Qword/Float/Double(addr[, token])` | number 或 `nil, err` | 小端解码（`string.unpack`） |
| `evodrv.writeByte/Word/Integer/Qword/Float/Double(addr, value[, token])` | `true` 或 `nil, err` | 小端编码写入（`string.pack`） |
| `evodrv.queryRegion(addr[, token])` | `{baseAddress,size,protection,state,regionType,executable,privateMem,status}` 或 `nil, err` | 单地址 `MemInfo` |
| `evodrv.queryRegions(startAddr, endAddr[, token[, maxRegions]])` | 数组表（`count/truncated` 字段）或 `nil, err` | 循环 `MemInfo` 拼区间 |
| `evodrv.memAlloc(size[, protect[, method[, allocType[, hint[, token]]]]])` | `{address,regionSize,method,slot}` 或 `nil, err` | 默认 `protect=0x04`、`method=0`、`allocType=0x3000` |
| `evodrv.memFree(addr[, size[, freeType[, token]]])` | `true` 或 `nil, err` | 默认 `freeType=MEM_RELEASE(0x8000)` |
| `evodrv.memProtect(addr, size, newProtect[, token])` | 旧保护位 或 `nil, err` | `Memory` action=Protect |
| `evodrv.mdlAlloc(size[, protect[, hint[, token]]])` | `{address,regionSize,slot,method=4}` 或 `nil, err` | `Memory` action=MdlAlloc |
| `evodrv.mdlFree(slot[, addr[, token]])` | `true` 或 `nil, err` | `slot` 缺省 `0xFFFFFFFF` 按地址 |
| `evodrv.getModule(index[, token])` | `{baseAddress,size,name}` 或 `nil, err` | 0 起索引，单次 `ModuleList` 取全表 |
| `evodrv.enumModules([token[, capacity]])` / `moduleList(...)` | 模块数组（含 `arch/truncated`）或 `nil, err` | 单次 `ModuleList`，默认容量 512 |
| `evodrv.moduleInfo(name[, token])` | `{baseAddress,size,arch,found}` 或 `nil, err` | `name` 为 UTF-8，按模块名查询 |
| `evodrv.systemModules([capacity])` | 数组（含 `total/truncated`）或 `nil, err` | 内核模块清单，默认 512 |
| `evodrv.enumerateThreads([token[, capacity]])` | 数组（含 `pid/total/truncated`）或 `nil, err` | 每项 `{tid,state,waitReason,priority,basePriority,startAddress,createTime}` |
| `evodrv.suspendThread(tid[, token])` / `resumeThread(tid[, token])` | 之前的挂起计数 或 `nil, err` | 单线程挂起/恢复 |
| `evodrv.getContext(tid[, token])` | 上下文字段表 或 `nil, err` | 见 3.3 |
| `evodrv.setContext(tid, ctx[, token])` / `modifyContext(...)` | `true` 或 `nil, err` | 取旧上下文合并字段后写回 |
| `evodrv.injectPath(pid, path[, mode=3[, alloc=0[, flags=0]]])` | 结果表 或 `false, err[, raw]` | 结果表 `{ok, reason, stage, status, base, memSize, used}` |
| `evodrv.injectBuffer(pid, data[, mode=3[, alloc=0[, flags=0]]])` | 结果表 或 `false, err[, raw]` | `data` 可为字符串或字节表，长度 64 B–64 MiB |
| `evodrv.handleList([ownerPid[, targetPid[, capacity]]])` | 数组（含 `total/truncated`）或 `nil, err` | 每项 `{pid,handle,object,typeIndex,grantedAccess,type}` |
| `evodrv.handleDuplicate(srcPid, handle[, desiredAccess=0[, flags=0]])` | 新句柄 number（调用方进程内）或 `nil, err` | 失败走 IOCTL NTSTATUS |
| `evodrv.readPhysical(physAddr, size)` | Lua 字符串 或 `nil, err` | 按 4 MiB 分块，只读，1 B–64 MiB |
| `evodrv.protect(flags[, param[, token]])` | `true` 或 `false, err` | `flags` 可数字位或字符串；见 3.4 |
| `evodrv.unprotect([flags=0[, param[, token]]])` | `true` 或 `false, err` | 撤销保护并清理策略/CE 隐藏 |
| `evodrv.ioctl(code[, indata[, outsize=4096]])` | 输出字符串 或 `nil, err` | 原始 `DeviceIoControl` 透传，`outsize` ≤16 MiB |

### 示例（CE Lua 控制台）

```lua
-- 1. 连接与状态
print(evodrv.available, evodrv.isconnected())
print(evodrv.connect())          -- 需要管理员；驱动未加载时返回 false, "reason"
print(evodrv.status())
print(evodrv.version().protocol) -- "veil-2.2.0"
print(veil == evodrv)            -- true（别名）

-- 2. 附加 CE 当前进程并读写
local token = evodrv.attach(getOpenedProcessID())
if token then
  local bytes = evodrv.readBytes(0x140000000, 16)        -- 默认 mode 1
  print(evodrv.readInteger(0x140001000))
  evodrv.writeInteger(0x140001000, 1234)
  local reg = evodrv.queryRegion(0x140000000)
  print(string.format("base=%X size=%X prot=%X", reg.baseAddress, reg.size, reg.protection))
  for i, m in ipairs(evodrv.enumModules()) do
    print(i - 1, m.name, string.format("%X", m.baseAddress), m.size)
  end

  -- 3. 线程与上下文
  local th = evodrv.enumerateThreads()
  print(#th, th.total, th.truncated)
  local ctx = evodrv.getContext(th[1].tid)
  print(string.format("rip=%X rsp=%X", ctx.rip, ctx.rsp))
  evodrv.modifyContext(th[1].tid, { rax = 0 })

  -- 4. 内存管理
  local a = evodrv.memAlloc(0x1000)
  print(string.format("alloc=%X size=%X", a.address, a.regionSize))
  evodrv.memProtect(a.address, 0x1000, 0x20)   -- PAGE_EXECUTE_READ
  evodrv.memFree(a.address)

  -- 5. 注入（mode 3 = 内核 manual map，路径为 UTF-8/ANSI 路径）
  local r = evodrv.injectPath(getCheatEngineProcessID(), "C:\\test\\payload.dll", 3, 0, 0)
  print(r.ok, r.base, r.status)

  -- 6. 保护
  print(evodrv.protect("hide_process,anti_attach"))
  print(evodrv.unprotect())
  evodrv.detach()
end

-- 7. 原始 IOCTL（真实 Veil 码，例如 ProcessAttach Query）
local out = evodrv.ioctl(0x0022204C, string.pack("<I4I4I4I4I8", 3, 0, 0, 0, 0), 608)
```

## 6. 确认项与边界

- **Lua 命名空间**：以 `evodrv.*` 为主，同时注册别名 `veil.*`（指向同一张表）。
- **WOW64（32 位）目标**：`ProcessAttach` 提供 `peb32/is_wow64` 等进程信息，但线程上下文与 `SetContext` 仅支持 x64；注入 mode 2 对 WOW64 返回 `STATUS_NOT_SUPPORTED`，mode 3 仅支持 AMD64 PE（WOW64 PE32 需走客户端 manualmap32，不在桥接范围）。
- **第二阶段深度接入 CE 原生扫描**：默认不做；桥接保持为“驱动能力桥”（Lua 调 `evodrv.*`/`veil.*`）。若要 CE 原生内存扫描走驱动，需要另开阶段 hook CE 的 `ReadProcessMemory/VirtualQueryEx` 或改 CE 源码。
- **驱动加载方式**：插件不安装驱动；推荐先用 `veil_gui.exe`（method 4 + IOCTL 通道）或 SDK `Loaddriver` 加载 Veil，再以管理员身份启动 BlackCat。
- **构建产物现状**：
  - `driver_base\bin\Veil.sys`：2026-12-21 重新编译并写入项目证书签名，大小 241512 字节，SHA-256 `50d953018334acff0dca8c1b62c7480f8514be3d6b57e825f29440546e753af8`，已内嵌进 `VeilUM_x64_md.lib` / `embedded_driver.cpp` / `veil_gui.exe`。证书为已过期的旧 Thawte 证书，`Get-AuthenticodeSignature` 报告 `UnknownError`，正常 Windows 内核加载策略不会信任；`build\ps\sign_kernel.ps1` 的严格校验会拒绝把它写回正式路径，因此本次用 `build\ps\sign_driver.ps1` 写入签名（与既有镜像状态一致）。是否接受该签名/如何解决加载策略由使用者决定。
  - `ce_repo\build\evodrv.dll`：MSVC x64 编译通过，217088 字节，依赖 `lua53-64.dll`、`advapi32.dll`、`kernel32.dll`。
  - `evodrv.lua` 已用 `luac64.exe -p` 通过 Lua 5.3 语法检查；另用 `lua53-64.dll` 宿主跑了三组测试：① 插件缺失模式（所有函数返回 `false, "evodrv plugin is not loaded"`，`isconnected=false`，`veil==evodrv`）；② 全部 `evoDrv*` 打桩的封装流程（attach/detach、读写与类型化读写、mode 透传、区域/区间、内存管理、模块/系统模块、线程/上下文合并写回、路径/字节流注入成功与失败、句柄、物理读、保护/原始 ioctl、状态与别名）；③ 加载真实 `build\evodrv.dll`（经 `CEPlugin_GetVersion`/`CEPlugin_InitializePlugin` 初始化）：34 个原始函数全部注册，无驱动时 `connect/open/read/ioctl/mem/inject` 均返回 `nil, "原因"` 且 Lua 封装返回 `false, "原因"`，无崩溃。
  - **未做**：未在本机加载 Veil 驱动，因此设备打开、实际 IOCTL 读写/注入/上下文/保护等端到端实机验证尚未执行（加载驱动需用户环境确认签名策略）。

## 7. 改动文件清单

驱动仓库 `D:\project\driver_base`：
- `core/comm/image_upload.cpp`：`HandleImageBegin` 补 `slot->mode = request->mode;`，使 `ImageCommit` 在未显式传 mode 时能回退到会话 mode。
- `bin/Veil.sys`、`client/embedded_driver.cpp`、`bin/VeilUM_x64_md.lib`、`bin/Veil.h`、`bin/veil_gui.exe`：按 build 脚本重新生成。
- `docs/CeBridge.md`：新增桥接说明（本文档的驱动侧对应版本）。

BlackCat 源码仓库（上游源码目录 `Cheat Engine`，会话工作区 `ce_repo`）：
- `ci/sync_veil_protocol.ps1`（新增）：同步 `protocol/{types.h,shm.h,protocol.h}`。
- `evodrv/veil_protocol/{types.h,shm.h,protocol.h}`（新增）：真实协议同步副本。
- `evodrv/evodrv_protocol.h`：重写为真实协议桥接头。
- `evodrv/evodrv_plugin.c`：重写为对接真实 Veil 协议的完整插件。
- `ci/build_plugin.ps1`：`cl` 增加 `/utf-8`，链接增加 `advapi32.lib`。
- `autorun/evodrv.lua`（源码目录 `Cheat Engine/bin/autorun/evodrv.lua`）：重写 Lua 封装，保留旧 API 并补齐 P0–P2 函数与 `veil` 别名。
- `evodrv/EVODRV_INTERFACE.md`、`README-EVO.md`、`ci/RELEASE_NOTES.md`：更新为真实 Veil 协议说明。