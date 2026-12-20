# BlackCat · EvoDrv 定制分支

本仓库是 [cheat-engine/cheat-engine](https://github.com/cheat-engine/cheat-engine) 的公开 fork，用于通过 **GitHub Actions 云编译** 最新版上游源码（Windows x64），并在构建阶段完成 **BlackCat** 品牌化与精简：

1. **BlackCat 品牌化**：`ci/brand_patch.ps1` 在编译前自动执行，替换窗口标题、版本信息（CompanyName / FileDescription / ProductName / OriginalFilename）、应用清单、全部界面/翻译文本中的品牌字符串，并生成专属的黑猫图标；输出程序名为 **`blackcat.exe`**。
2. **精简**：
   - 只构建 64 位主程序，仅保留简体中文语言包（强制 `PreferedLanguage=zh_CN`），移除繁体中文及其它语言。
   - 剔除不常用功能对应的脚本 / 资源 / DLL（Java、.NET、Mono、CEShare、DirectX 覆盖层、Intel PT、XA 音乐播放器、修改器生成器模板、伪代码视图、`celua.txt` 文档、重复的根级 po、未使用的 80 余个头文件等）。
   - 产物目录保持干净整洁，`include\` 仅保留 SpeedhackV3 / celib 所需的 6 个头文件。
3. **EvoDrv 桥接层（对接真实 Veil 驱动）**：CE 侧桥接已从占位协议切换为真实 Veil 2.2.0 协议（`\\.\VeilDev_XXXXXXXX`、IOCTL `0x00222xxx`），支持进程附加/线程上下文、分块读写、内存管理、模块/系统模块、注入、句柄、物理读与调试保护映射；驱动本体仍在 `driver_base` 仓库维护，插件不负责安装驱动。

## 产物

每次推送（或手动触发 `Build BlackCat (EvoDrv Edition)` 工作流）都会：

- 执行 `ci/brand_patch.ps1`：生成 BlackCat 图标、修改 `cheatengine.lpi` 品牌/版本信息、替换源码与翻译中的品牌字符串
- 安装 Lazarus 2.2.2 / FPC 3.2.2（带缓存）
- 用 `lazbuild --bm="Release 64-Bit"` 编译 `Cheat Engine/cheatengine.lpi` → `Cheat Engine/bin/blackcat.exe`
- 用 MSVC x64 编译 `evodrv/evodrv_plugin.c` → `evodrv.dll`
- 运行 `ci/package_dist.ps1` 组装干净的 `BlackCat-win64` 目录并打包 `BlackCat-win64.zip`
- 发布到 **Releases**（标签 `blackcat-YYYYMMDD-rN`，标题 `BlackCat EvoDrv 定制版 ...`），同时上传 workflow artifact

## 目录说明

| 路径 | 说明 |
| --- | --- |
| `.github/workflows/build.yml` | 云编译 + 打包 + 发布 Release 的工作流 |
| `ci/brand_patch.ps1` | 构建前 BlackCat 品牌化补丁（图标生成 / lpi 版本信息 / 源码与 po 文本替换） |
| `ci/build_plugin.cmd` / `ci/build_plugin.ps1` | 编译 EvoDrv CE 插件（MSVC x64） |
| `ci/package_dist.ps1` | 精简打包脚本（保留/剔除清单见脚本头部注释） |
| `ci/RELEASE_NOTES.md` | Release 说明模板 |
| `evodrv/evodrv_protocol.h` | EvoDrv / Veil 桥接协议头 |
| `evodrv/evodrv_plugin.c` / `.def` | EvoDrv CE 插件源码 |
| `evodrv/veil_protocol/` | 同步自驱动仓库的真实 Veil 协议头 |
| `evodrv/EVODRV_INTERFACE.md` | 驱动接口方案文档 + Lua API 说明（包内位于 `docs\EVODRV_INTERFACE.md`） |
| `Cheat Engine/bin/autorun/evodrv.lua` | 启动自动加载的 `evodrv.*` / `veil.*` Lua 封装 |

> 说明：`Cheat Engine/` 源码目录名与 lpi/lpr 文件名保持上游原样，便于持续同步上游；用户可见的品牌、程序名、图标与打包目录均为 **BlackCat**。

## 许可证

上游 Cheat Engine 的许可证适用于本仓库的全部上游代码；新增的 `evodrv/`、`ci/`、`.github/` 改动同样遵循上游许可证（GPLv3）。