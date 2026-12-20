# Cheat Engine · EvoDrv 定制分支

本仓库是 [cheat-engine/cheat-engine](https://github.com/cheat-engine/cheat-engine) 的公开 fork，用于通过 **GitHub Actions 云编译**最新版 Cheat Engine（Windows x64），并在上游基础上做两件事：

1. **精简**：只构建 64 位主程序，移除不常用功能对应的脚本 / 资源 / DLL（Java、.NET、Mono、CEShare、DirectX 覆盖层、Intel PT、XA 音乐播放器、修改器生成器模板、非中文语言包等），产物目录保持干净整洁。
2. **EvoDrv 驱动接口方案**：预留一套与自研内核驱动对接的桥接层（协议头 + CE 插件 DLL + autorun Lua + 文档），驱动由用户自行编写，后续按驱动接口文档替换协议常量即可。

## 产物

每次推送（或手动触发 `Build Cheat Engine (EvoDrv Edition)` 工作流）都会：

- 安装 Lazarus 2.2.2 / FPC 3.2.2（带缓存）
- 用 `lazbuild --bm="Release 64-Bit"` 编译 `Cheat Engine/cheatengine.lpi`
- 用 MSVC x64 编译 `evodrv/evodrv_plugin.c` → `evodrv.dll`
- 运行 `ci/package_dist.ps1` 组装干净的 `CheatEngine-Evo-win64` 目录并打包 zip
- 发布到 **Releases**（标签 `evo-YYYYMMDD-rN`），同时上传 workflow artifact

## 目录说明

| 路径 | 说明 |
| --- | --- |
| `.github/workflows/build.yml` | 云编译 + 打包 + 发布 Release 的工作流 |
| `ci/build_plugin.cmd` | 插件编译脚本（MSVC x64） |
| `ci/package_dist.ps1` | 精简打包脚本（保留/剔除清单见脚本头部注释） |
| `ci/RELEASE_NOTES.md` | Release 说明模板 |
| `evodrv/evodrv_protocol.h` | EvoDrv 协议草案（驱动与 CE 侧共用） |
| `evodrv/evodrv_plugin.c` / `.def` | EvoDrv CE 插件源码 |
| `evodrv/EVODRV_INTERFACE.md` | 驱动接口方案文档 + Lua API 说明 |
| `Cheat Engine/bin/autorun/evodrv.lua` | CE 启动自动加载的 `evodrv.*` Lua 封装 |

## 许可证

上游 Cheat Engine 的许可证适用于本仓库的全部上游代码；新增的 `evodrv/`、`ci/`、`.github/` 改动同样遵循上游许可证（GPLv3）。