# EvoDrv 驱动接口方案（DRAFT v1.0）

> 状态：**草案 / 占位协议**。驱动本体由你自行编写；等你提供驱动接口文档后，只需要按本文第 7 节替换协议常量/结构体（以及必要时调整插件的封包代码），GitHub Actions 会自动重新编译并发布，无需改动 Lua 层。

## 1. 目标

- 在 Cheat Engine 内部留出一套**可插拔的内核驱动接口**（EvoDrv），把 CE 侧的高层能力（读/写目标内存、查询内存区域、枚举模块、**调试保护**等）委托给自研驱动完成。
- 驱动未安装 / 未连接时 CE 一切照旧工作，不弹错、不阻塞启动。
- 以最小代价对接未来的真实驱动文档：协议集中在一个头文件里，改动面可控。

## 2. 架构

```
┌──────────────────────────────────────────────────────────────────────┐
│ Cheat Engine Lua 脚本 / 地址表脚本 / 控制台                           │
│    evodrv.attach(pid)  evodrv.readBytes()  evodrv.protect()  ...      │
└───────────────────────────────┬──────────────────────────────────────┘
                                │  Lua 调用
┌───────────────────────────────▼──────────────────────────────────────┐
│ autorun\evodrv.lua  （开机自动加载，封装 + 状态管理）                  │
└───────────────────────────────┬──────────────────────────────────────┘
                                │  loadPlugin("plugins\evodrv.dll")
┌───────────────────────────────▼──────────────────────────────────────┐
│ plugins\evodrv.dll  （CE 插件，导出 evoDrv* Lua 函数）                 │
│   evoDrvConnect / evoDrvReadMemory / evoDrvProtect / evoDrvIoctl ...  │
└───────────────────────────────┬──────────────────────────────────────┘
                                │  DeviceIoControl(\\.\EvoDrv, IOCTL_EVODRV_*)
┌───────────────────────────────▼──────────────────────────────────────┐
│ EvoDrv.sys  （你的内核驱动，自行实现）                                 │
└──────────────────────────────────────────────────────────────────────┘
```

涉及的文件（仓库内）：

| 文件 | 作用 |
| --- | --- |
| `evodrv/evodrv_protocol.h` | **唯一协议契约**：设备名、IOCTL 号、结构体、能力位、状态码、保护标志位。驱动与 CE 插件共用。 |
| `evodrv/evodrv_plugin.c` / `.def` | CE 插件源码（MSVC x64 编译为 `evodrv.dll`）。 |
| `Cheat Engine/bin/autorun/evodrv.lua` | CE 启动自动执行的封装脚本，暴露 `evodrv.*`。 |
| `ci/build_plugin.cmd` | 插件编译脚本（CI 与本地通用）。 |
| `ci/package_dist.ps1` | 打包脚本，输出干净的 `CheatEngine-Evo-win64` 目录与 zip。 |

## 3. 设备与传输约定

- 设备名：用户态 `\\.\EvoDrv`，内核 `\Device\EvoDrv`，符号链接 `\DosDevices\EvoDrv`（即 `\??\EvoDrv`）。
- 设备类型：`0x8333`（自定义设备类型区间，避免与 `FILE_DEVICE_UNKNOWN` 驱动冲突）。
- 打开方式：`CreateFileA("\\\\.\\EvoDrv", GENERIC_READ|GENERIC_WRITE, FILE_SHARE_READ|FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL)`。
- 全部 IOCTL 使用 `METHOD_BUFFERED` + `FILE_ANY_ACCESS`，编号规则 `CTL_CODE(0x8333, 0x800 + n, 0, 0)`。
- 多字节字段一律小端（x86/x64 原生）。
- 字符串为 UTF-16（`evo_u16[]`，NUL 结尾）。
- `token`：驱动为「已打开的进程」生成的**不透明句柄**（0 永远无效）。建议取小的非零整数（如句柄表下标），对 Lua 更友好。驱动必须校验 token 与请求的合法性，不信任用户态传入的任何指针。

## 4. 协议版本与能力协商

连接后先调用 `IOCTL_EVODRV_GET_VERSION`，驱动返回 `EVODRV_VERSION_INFO`：

| 字段 | 说明 |
| --- | --- |
| `protocolVersion` | 驱动实现的协议版本，应为 `EVODRV_PROTOCOL_VERSION`（当前 `0x00010000` = 1.0） |
| `driverVersion` | 驱动自定义版本号（构建号） |
| `capabilities` | 能力位掩码 `EVODRV_CAP_*` |
| `maxReadSize` / `maxWriteSize` | 单次读写上限（0 表示默认 1 MiB） |

能力位：

| 位 | 含义 |
| --- | --- |
| `EVODRV_CAP_READ` | 支持 `READ_MEMORY` |
| `EVODRV_CAP_WRITE` | 支持 `WRITE_MEMORY` |
| `EVODRV_CAP_QUERY_REGION` | 支持 `QUERY_REGION` |
| `EVODRV_CAP_ENUM_MODULES` | 支持 `ENUM_MODULES` |
| `EVODRV_CAP_PROTECT` | 支持 `PROTECT` / `UNPROTECT` |
| `EVODRV_CAP_HIDE` | 保护能力中包含「进程隐藏」 |
| `EVODRV_CAP_ANTI_ATTACH` | 保护能力中包含「阻止调试器附加」 |

CE 侧（`evodrv.lua`）可按能力位判断某个功能是否可用。

## 5. IOCTL 一览

| Function | 名称 | 输入 | 输出 | 说明 |
| --- | --- | --- | --- | --- |
| `0x800` | `IOCTL_EVODRV_GET_VERSION` | — | `EVODRV_VERSION_INFO` (32 B) | 版本与能力探测 |
| `0x801` | `IOCTL_EVODRV_OPEN_PROCESS` | `EVODRV_OPEN_PROCESS_REQUEST` (16 B) | `EVODRV_PROCESS_INFO` (32 B) | 打开目标进程，返回 token |
| `0x802` | `IOCTL_EVODRV_CLOSE_PROCESS` | `EVODRV_TOKEN_REQUEST` (16 B) | — | 关闭进程句柄（可选实现） |
| `0x803` | `IOCTL_EVODRV_READ_MEMORY` | `EVODRV_READ_REQUEST` (24 B) | 原始数据（`size` 字节） | 必须整段读成功才算成功，否则返回错误让调用方缩小重试 |
| `0x804` | `IOCTL_EVODRV_WRITE_MEMORY` | `EVODRV_WRITE_REQUEST` (24 B) + 数据 | — | 写入指定字节 |
| `0x805` | `IOCTL_EVODRV_QUERY_REGION` | `EVODRV_QUERY_REGION_REQUEST` (24 B) | `EVODRV_REGION_INFO` (32 B) | 查询地址所在内存区域（保护属性/类型） |
| `0x806` | `IOCTL_EVODRV_ENUM_MODULES` | `EVODRV_MODULE_REQUEST` (16 B) | `EVODRV_MODULE_INFO` (544 B) | 按索引枚举模块，越界返回 `EVODRV_STATUS_NO_MORE_DATA` |
| `0x807` | `IOCTL_EVODRV_PROTECT` | `EVODRV_PROTECT_REQUEST` (24 B) | — | 施加「调试保护」能力 |
| `0x808` | `IOCTL_EVODRV_UNPROTECT` | `EVODRV_PROTECT_REQUEST` (24 B) | — | 撤销保护（`flags=0` 表示全部撤销） |

所有结构体在 `evodrv_protocol.h` 中带 `EVODRV_CHECK` 编译期尺寸断言，字段顺序/大小一目了然。

### 5.1 状态码

响应结构体里的 `status` 字段使用以下值（`NTSTATUS` 可由驱动映射到它们）：

| 值 | 名称 | 含义 |
| --- | --- | --- |
| 0 | `EVODRV_STATUS_OK` | 成功 |
| 1 | `EVODRV_STATUS_ERROR` | 通用失败 |
| 2 | `EVODRV_STATUS_NOT_SUPPORTED` | 驱动不支持该功能 |
| 3 | `EVODRV_STATUS_INVALID_PARAMETER` | 参数非法 |
| 4 | `EVODRV_STATUS_NO_MORE_DATA` | 模块枚举结束 |
| 5 | `EVODRV_STATUS_ACCESS_DENIED` | 无权限 |
| 6 | `EVODRV_STATUS_PROCESS_NOT_FOUND` | 进程不存在 |
| 7 | `EVODRV_STATUS_INVALID_TOKEN` | token 无效/已关闭 |
| 8 | `EVODRV_STATUS_PARTIAL_COPY` | 只能部分读写 |
| 9 | `EVODRV_STATUS_BUFFER_TOO_SMALL` | 输出缓冲区不足 |
| 10 | `EVODRV_STATUS_TIMEOUT` | 超时 |

## 6. 调试保护接口（草案）

`IOCTL_EVODRV_PROTECT` / `IOCTL_EVODRV_UNPROTECT` 共用 `EVODRV_PROTECT_REQUEST { token, param, pid, flags }`。
`flags` 为位掩码（**具体语义等你提供驱动文档后定稿**，当前为占位约定）：

| 位 | 名称 | 占位语义 |
| --- | --- | --- |
| `0x01` | `EVODRV_PROTECT_HIDE_PROCESS` | 对非授权工具隐藏目标进程 |
| `0x02` | `EVODRV_PROTECT_BLOCK_DEBUGGER` | 阻止外部调试器附加到目标 |
| `0x04` | `EVODRV_PROTECT_HIDE_CE` | 对目标隐藏 CE 自身进程/窗口/模块 |
| `0x08` | `EVODRV_PROTECT_ANTI_ATTACH` | 加固调试对象 / PEB 标志，对抗附加检测 |
| `0x10` | `EVODRV_PROTECT_PROTECT_MEMORY` | 阻止非驱动方改写目标内存 |

- `param`：驱动自定义附加参数（0 = 默认）。
- `token == 0` 时允许用 `pid` 指定目标进程。
- Lua 中既可以用数字位掩码，也可以用容易读的字符串：`"hide_process,anti_attach"`、`"all"`。

## 7. 拿到真实驱动文档后怎么对接

1. **对照 IOCTL 号**：改 `evodrv/evodrv_protocol.h` 里的 `EVODRV_DEVICE_TYPE`、`EVODRV_FN_*`、`EVODRV_IOCTL()` 宏（若驱动用别的 `METHOD_*` / 设备类型，一并在此改）。
2. **对照结构体**：把 `EVODRV_VERSION_INFO`、`EVODRV_OPEN_PROCESS_REQUEST`、`EVODRV_PROCESS_INFO`、`EVODRV_READ_REQUEST`、`EVODRV_WRITE_REQUEST`、`EVODRV_REGION_INFO`、`EVODRV_MODULE_REQUEST`、`EVODRV_MODULE_INFO`、`EVODRV_PROTECT_REQUEST` 替换为驱动定义（或写转换函数）。
3. **驱动特有指令**：你的驱动里任何「新功能 / 私有 IOCTL」都可以立即通过现成的 `evoDrvIoctl(code, inbuf, outsize)`（Lua：`evodrv.ioctl(code, indata, outsize)`）调用，**不需要重新编译插件**。
4. **语义不同的函数**：只改 `evodrv/evodrv_plugin.c` 中对应的 `l_*` 函数（每个函数都很短：填结构体 → `DeviceIoControl` → 回传结果）。
5. `git push` 后 GitHub Actions 自动重新编译插件 → 组装 `plugins\evodrv.dll` → 发布新的 Release。

## 8. Lua API（`evodrv.*`，由 `autorun\evodrv.lua` 提供）

插件不存在或驱动未安装时，`evodrv.available == false`，所有函数返回 `false/"...", "reason"`，不会弹窗报错。

| 函数 | 返回 | 说明 |
| --- | --- | --- |
| `evodrv.available` | boolean | 插件是否已加载 |
| `evodrv.connect([deviceName])` | `true` 或 `false, err` | 打开 `\\.\EvoDrv`（默认设备名） |
| `evodrv.disconnect()` | `true` | 关闭设备 |
| `evodrv.isconnected()` | boolean | 设备句柄是否有效 |
| `evodrv.version()` | table 或 `nil, err` | `{protocol="1.0", protocolVersion, driverVersion, capabilities, flags, maxReadSize, maxWriteSize}` |
| `evodrv.attach([pid [, access]])` | token 或 `false, err` | 连接并打开目标进程；`pid` 缺省取 CE 当前选中的进程；`access` 默认 3（读+写） |
| `evodrv.detach()` | `true` | 关闭当前目标进程句柄 |
| `evodrv.status()` | table | `{available, connected, pid, token}` |
| `evodrv.readBytes(address, size [, token])` | string 或 `nil, err` | 读取原始字节 |
| `evodrv.writeBytes(address, data [, token])` | `true` 或 `nil, err` | `data` 可为字符串或字节表 |
| `evodrv.readByte/readWord/readInteger/readQword/readFloat/readDouble(address)` | number 或 `nil, err` | 小端解码 |
| `evodrv.writeInteger/writeQword/writeFloat/writeDouble(address, value)` | `true` 或 `nil, err` | 小端编码写入 |
| `evodrv.queryRegion(address [, token])` | `{baseAddress, size, protection, state, regionType}` 或 `nil, err` | 查询内存区域 |
| `evodrv.getModule(index [, token])` | `{baseAddress, size, name}` 或 `nil, err` | 按索引取模块（0 起） |
| `evodrv.enumModules([token])` | table 数组 或 `nil, err` | 枚举全部模块 |
| `evodrv.protect(flags [, param [, token]])` | `true` 或 `false, err` | 施加调试保护；`flags` 可用整数或 `"hide_process,anti_attach"` / `"all"` |
| `evodrv.unprotect([flags [, param [, token]]])` | `true` 或 `false, err` | 撤销保护（缺省 `flags=0` 全部撤销） |
| `evodrv.ioctl(code [, indata [, outsize]])` | string 或 `nil, err` | 原始 `DeviceIoControl` 逃生口 |

底层还注册了不带封装的原生函数（全局 `evoDrvConnect`、`evoDrvOpenProcess`、`evoDrvReadMemory`、`evoDrvWriteMemory`、`evoDrvQueryRegion`、`evoDrvGetModule`、`evoDrvProtect`、`evoDrvUnprotect`、`evoDrvIoctl`、`evoDrvCloseProcess`、`evoDrvDisconnect`、`evoDrvIsConnected`、`evoDrvGetVersion`），需要时可绕过封装直接调用。

### 示例（CE Lua 控制台）

```lua
-- 1. 基本检查
print(evodrv.available, evodrv.isconnected())
if evodrv.available then
  local ok, err = evodrv.connect()
  print(ok, err)
  print(evodrv.version())
end

-- 2. 附加到 CE 当前进程并通过驱动读写
local token = evodrv.attach(getOpenedProcessID())
if token then
  local bytes = evodrv.readBytes(0x140000000, 16)      -- 返回 Lua 字符串
  print(bytes and bytes:gsub(".", function(c) return string.format("%02X ", c:byte()) end))
  evodrv.writeInteger(0x140001000, 1234)
  print(evodrv.readInteger(0x140001000))

  local reg = evodrv.queryRegion(0x140000000)
  print(reg and string.format("base=%X size=%X protect=%X", reg.baseAddress, reg.size, reg.protection))

  for i, m in ipairs(evodrv.enumModules()) do
    print(i - 1, m.name, string.format("%X", m.baseAddress), m.size)
  end
end

-- 3. 调试保护（占位语义，等驱动定稿）
if token then
  print(evodrv.protect("hide_process,anti_attach"))
  -- 取消：evodrv.unprotect("hide_process,anti_attach")
end

-- 4. 原始 IOCTL（对接私有功能）
-- local out = evodrv.ioctl(0x83338800, "\x01\x00\x00\x00", 64)
```

## 9. 驱动侧实现建议（供编写驱动时参考）

- **入口校验**：`IoCreateDevice` 后 `IoCreateSymbolicLink(\DosDevices\EvoDrv)`；IRP_MJ_CREATE / CLOSE / DEVICE_CONTROL 均需处理；建议用 `IoValidateDeviceIoControlAccess` 或自行校验打开者（防止任意进程滥用 `\\.\EvoDrv`——比如校验调用方进程名/PID 白名单，或要求先用 `IOCTL_EVODRV_GET_VERSION` 做握手）。
- **参数校验**：所有地址、长度、结构体大小都要校验；METHOD_BUFFERED 下输入/输出缓冲位于 `Irp->AssociatedIrp.SystemBuffer`，长度取 `Parameters.DeviceIoControl.InputBufferLength/OutputBufferLength`，绝不信任用户态指针。
- **token 表**：用 `ExAllocatePool2` 维护进程句柄表，`OPEN_PROCESS` 时引用目标 `EPROCESS`（如 `PsLookupProcessByProcessId`），`CLOSE_PROCESS` / 卸载驱动时 `ObDereferenceObject` 释放；关闭后 token 立即失效。
- **读写内存**：优先 `MmCopyVirtualMemory`（失败可退化为 `KeStackAttachProcess` + `ProbeForRead/Write` 或 `RtlCopyMemory` 包裹 `__try/__except`）；跨页/跨区域时分段处理；单次上限建议与 `maxReadSize/maxWriteSize` 一致（默认 1 MiB）。
- **模块枚举**：遍历 `PsLoadedModuleList`（或目标进程 PEB 的 `Ldr` 链表），按加载顺序返回，索引越界返回 `EVODRV_STATUS_NO_MORE_DATA`。
- **调试保护**：按你的设计实现隐藏/反附加等；强烈建议把「保护」与「token 生命周期」绑定，`UNPROTECT` 或关闭 token 时恢复原状，避免系统残留异常状态。
- **稳定性**：所有对用户内存的访问都要有异常保护；不要持有全局锁做耗时拷贝；不阻塞 `PASSIVE_LEVEL` 以外的分页内存访问。

## 10. 当前状态 / 待办

- [x] CE 侧桥接层（协议头 + 插件 DLL + autorun Lua + 文档）已落地并随 CI 编译。
- [x] CI 产物包含 `plugins\evodrv.dll`、`autorun\evodrv.lua`、`EVODRV_INTERFACE.md`。
- [ ] 用真实驱动接口文档替换第 4–6 节的占位常量/结构体，并补一份 `evodrv_protocol.h` 对照表。
- [ ] 若驱动提供「把 CE 的所有内存读取都接管」这类深度集成需求，再在 CE 核心侧增加开关（目前先通过 Lua API 调用，不动 CE 主程序逻辑）。