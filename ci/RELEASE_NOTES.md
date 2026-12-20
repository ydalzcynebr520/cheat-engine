# Cheat Engine EvoDrv 定制版（Windows x64）

由 GitHub Actions 自动云编译的 Cheat Engine 精简定制版（源码基线：upstream `cheat-engine/cheat-engine` master）。

## 这个包包含什么

- `cheatengine-x86_64.exe`：Cheat Engine 64 位主程序（Lazarus 2.2.2 / FPC 3.2.2，Release 64-Bit 优化构建）
- `lua53-64.dll`：Lua 5.3 运行时
- `plugins\evodrv.dll` + `autorun\evodrv.lua`：**EvoDrv 驱动接口桥**（CE 插件 + 自动加载脚本）
- `win64\`：`dbghelp.dll`、`sqlite3.dll`、`symsrv.dll`（符号解析 / 指针扫描所需）
- `include\`：`{$c}` C 代码块头文件（SpeedhackV3 依赖）
- `autorun\`：仅保留常用功能脚本（自动保存、会话保存、Speedhack v3、伪代码视图、Lua 符号等）
- `languages\`：简体中文 / 繁体中文 + `language.ini`（跟随系统语言）
- `EVODRV_INTERFACE.md`：驱动接口协议草案与 Lua API 文档

## 已精简掉的内容

- 32 位主程序、AVX2 变体、`win32\`、`clibs32\`、`lua53-32.dll`
- DirectX 覆盖层 Hook（`CED3D9/10/11Hook*.dll`、`d3dhook*.dll`，修改器生成器的 D3D 叠加）
- `libmikmod*.dll`（修改器背景音乐）、`libipt-*.dll`（Intel PT / Ultimap2）
- 修改器生成器模板（`standalonephase1.dat`、`tiny.dat`）
- `lua_extra\`（独立 lua/luac 开发工具）、`win64\old\`（旧版 dbghelp）
- Java / .NET / Mono 数据收集脚本及其资源（`java*.lua`、`dotnet*.lua`、`monoscript.lua` 等）
- CEShare 在线脚本、AndTools（安卓工具）、BabyCE、BigEndian、Emurpm、Ultimap2、PatchScan、ModuleListScan、SplitScan、Affinity、CPUID、LuaHook、版本检查（联网更新提示）
- 除中文以外的语言包（de_DE / fr_FR / it_IT / ru_RU）

## 驱动接口（EvoDrv）

驱动本身由用户自行实现。CE 侧已预留完整桥接层：

- 协议头：`evodrv_protocol.h`（设备名 `\\.\EvoDrv`，IOCTL 号、请求/响应结构体、能力位、保护标志位）
- 插件：`plugins\evodrv.dll`（导出 `evoDrv*` 系列 Lua 函数）
- 脚本：`autorun\evodrv.lua`（自动加载插件并提供 `evodrv.*` 封装）

在 CE 的 Lua 控制台中可以这样用（驱动未安装时 `evodrv.available == false`，不会报错）：

```lua
print(evodrv.status())
evodrv.attach(getOpenedProcessID())
local b = evodrv.readBytes(0x140000000, 16)
evodrv.writeBytes(0x140000000, string.char(0x90, 0x90))
print(evodrv.queryRegion(0x140000000).size)
evodrv.protect("hide_process,anti_attach")
evodrv.detach()
```

> 当前协议仍是 **DRAFT 占位版**：拿到驱动接口文档后，只需更新 `evodrv/evodrv_protocol.h`（必要时改 `evodrv/evodrv_plugin.c` 的封包）并推送，Actions 会自动重新构建发布。