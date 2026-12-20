# BlackCat EvoDrv 定制版（Windows x64 · 简体中文）

由 GitHub Actions 自动云编译的 BlackCat 精简定制版（源码基线：upstream `cheat-engine/cheat-engine` master，构建前由 `ci/brand_patch.ps1` 完成品牌化）。

## 这个包包含什么

- `blackcat.exe`：BlackCat 64 位主程序（Lazarus 2.2.2 / FPC 3.2.2，Release 64-Bit 优化构建）
  - 窗口标题、关于信息、版本资源（CompanyName / FileDescription / ProductName / OriginalFilename）、应用清单均已替换为 BlackCat
  - 使用全新生成的黑猫多尺寸应用图标（16–256px）
- `lua53-64.dll`：Lua 5.3 运行时
- `plugins\evodrv.dll` + `autorun\evodrv.lua`：**EvoDrv / Veil 驱动接口桥**（CE 插件 + 自动加载脚本）
- `win64\`：`dbghelp.dll`、`sqlite3.dll`、`symsrv.dll`、`symsrv.yes`（符号解析 / SQLite 所需）
- `clibs64\lfs.dll`：autorun 脚本依赖的 Lua 文件系统库
- `include\`：仅保留 SpeedhackV3 / celib 所需的 6 个头文件（`stdint.h`、`stddef.h`、`stdarg.h`、`vadefs.h`、`_mingw.h`、`celib.h`）
- `autorun\`：仅保留常用脚本（自动保存、会话保存、Speedhack v3、驱动桥接 `evodrv.lua`、celib、少量辅助脚本）
- `languages\`：**仅简体中文**（`language.ini` 强制 `PreferedLanguage=zh_CN`，`zh_CN\` 内含 `blackcat*.po`、`lclstrconsts.po`、`SaveSessions.po`）
- `docs\EVODRV_INTERFACE.md`：驱动接口协议与 Lua API 文档

## 已精简 / 去品牌特征的内容

- 移除 32 位主程序、AVX2 变体、`win32\`、`clibs32\`、`lua53-32.dll`
- 移除 DirectX 覆盖层 Hook、`libmikmod*.dll`、`libipt-*.dll`、修改器生成器模板、`lua_extra\`、`win64\old\`
- 移除 `celua.txt`、重复的根级 `.po`、未使用的 80+ 个 C 头文件
- 移除 Java / .NET / Mono / CEShare / AndTools / BabyCE / BigEndian / Emurpm / Ultimap2 / PatchScan / ModuleListScan / SplitScan / Affinity / CPUID / LuaHook / 版本检查 / 伪代码视图脚本及其翻译
- 仅保留简体中文，移除繁体中文和其它语言包
- 源码与翻译中的 `Cheat Engine` / `cheat engine` / `Dark Byte` / `cheatengine.org` 等品牌字符串、可执行文件名与翻译文件名均替换为 BlackCat（保留内部 API 标识符与文件格式签名以确保功能正常）
- 说明：以上属于文本/资源层面的品牌特征清理，可降低字符串特征误报，但无法保证对所有行为型杀软“免杀”

## 驱动接口（EvoDrv / Veil）

驱动本身由用户自行实现/加载。BlackCat 侧已内置完整桥接层：

- 协议头：`evodrv/evodrv_protocol.h` + `evodrv/veil_protocol/`（真实 Veil 协议）
- 插件：`plugins\evodrv.dll`（导出 `evoDrv*` 系列 Lua 函数）
- 脚本：`autorun\evodrv.lua`（自动加载插件并提供 `evodrv.*` / `veil.*` 封装）
- 文档：`docs\EVODRV_INTERFACE.md`（设备发现、IOCTL 映射、Lua API、调试保护等）

在 BlackCat 的 Lua 控制台中可直接使用 `evodrv.*`（驱动未安装时 `evodrv.available == false`，不会报错）。详细函数与实时协议同步方式见包内 `docs\EVODRV_INTERFACE.md`。