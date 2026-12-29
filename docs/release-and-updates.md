# 发布与自动更新

## 概述与更新方式

本项目两端均采用**完整包自动更新**架构：

- **Windows**：完整 ZIP（`UmamusumeAss-v{V}-win-x64-full.zip`），包含程序与官方 `resource/` 目录；另附安装包（`UmamusumeAss-v{V}-win-x64-setup.exe`）供手动安装。
- **macOS**：完整 `.app.zip`（`UmamusumeAss-v{V}-osx-arm64.app.zip`），包含完整的 `UmamusumeAss.app`（内置 `Contents/Resources/resource/`）。

Release 不需要附带 manifest JSON、`.sig` 签名文件或 delta 差分包。程序与资源打包一同发布，用户在应用内完成下载后点击“重启更新”，由后台助手安全替换并重新启动。

> 旧版本升级说明：从早期更新协议升级时，须完全退出旧版本应用，手动下载最新安装包或完整 ZIP 覆盖运行一次；此后两端均可在应用内自动检查、校验并重启更新。

## 检查、下载与校验协议

1. **Release 过滤**：
   - 仅查询正式 `vX.Y.Z` Release 标签，忽略 draft、prerelease、独立资源 Release（如 `resource-v*`）及 GitHub 自动源码包。
   - 按 SemVer 从高到低匹配当前操作系统的完整包；高版本缺少本机包时跳过并寻找较低可用版本。
   - 缺少有效 GitHub SHA-256 摘要（`digest: sha256:...`）时明确提示无法校验并引导手动下载，不误报“无更新”。
   - “跳过此版本”只影响启动自动检查，手动检查仍列出该版本。
2. **下载与解压校验**：
   - 断线或 30 秒无数据时自动重试；取消、断网或退出后保留已下载部分，下次断点续传。
   - 下载完成后校验 SHA-256 摘要，不一致立即删除。
   - 安全解压至受保护的暂存目录，防御路径遍历、绝对路径、重复路径、符号链接及超限解压包（单文件 ≤ 1 GB、总量 ≤ 2 GB、文件数 ≤ 10,000）。
   - 核对包内版本文件（Windows 为 `version.txt`，macOS 为 `Contents/Resources/version.txt`）与 Release tag 严格一致。
3. **本地文件清单 (Local Inventory)**：
   - 客户端解压校验通过后在暂存目录生成 `local-inventory.json`，供独立更新助手在主程序退出后再次核对暂存文件与助手自身，无需发布者上传。

## 下载缓存

位于程序数据目录的 `updates/`（Windows：`%LOCALAPPDATA%\UmamusumeAss`，macOS：`~/Library/Application Support/UmamusumeAss`）：

| 路径 | 内容 | 清理时机 |
| --- | --- | --- |
| `release-cache/releases.json` | Release 列表与 ETag | 手动清理 |
| `{id}/*.part` | 未下载完的更新包 | 下载完成、出现更新的版本或手动清理 |
| `{id}/payload/` + `local-inventory.json` | 已解压、等待重启安装的更新（ZIP 解压后删除） | 安装成功、出现更新的版本或手动清理 |

每次启动自动清理已安装或被取代的更新、旧版机制遗留文件以及未使用的资源副本（macOS `runtime/views/`，Windows `resources/{bases,views}/`）；安装助手运行中或存在待恢复的中断安装时不删除相关文件。设置页显示缓存大小并支持手动清理。

## 代码结构

- `src/Umamusume.UpdateCore`：两端共用。`UpdateSession` 为唯一状态机，`UpdateChecker` 查找版本，`UpdatePackageStore` 负责下载、校验、解压与缓存，`UpdateTexts` 提供文案。
- 各平台分别实现 `IUpdateInstaller`（`MacProgramInstaller`、`WindowsProgramInstaller`）和 `UpdateCache`。
- 安装助手始终来自**新版本**包，清单与启动参数由**旧版本**写出，因此助手必须兼容旧版本格式。

## 安装与用户数据保留

1. **Windows 更新器 (`UmamusumeAssUpdater.exe`)**：
   - 使用互斥量 `Local\UmamusumeAss.Updater.v2` 防并发。
   - 等待主程序退出、备份原目录、替换文件（官方 `resource/` 整体换新，避免已删资源残留），失败则自动回滚，完成后拉起新版本。
2. **macOS 更新助手 (`Umamusume.MacUpdater`)**：
   - 校验 candidate bundle 与 `local-inventory.json`，使用同卷原子替换（`renameatx_np`）交换 `.app`。
   - 启动新版本执行 `--update-health` 健康检查（主窗口、原生核心、资源目录），失败或超时立即回滚；中途异常退出时下次启动自动恢复。
3. **用户数据**：应用始终以当前安装包内置资源为基准，启动时清理遗留 `active.json`。用户配置（`config.json`）、任务列表（`tasks.json`）与用户资源覆盖（`resource-overrides/`）独立保存在用户数据目录，更新过程严格保留。

## 发布流程

1. 确认 `version.txt` 已更新为正确的语义化版本号（如 `0.3.1`）并推送到 `main` / `master`。
2. 在 GitHub Actions 手动触发 `Release` workflow（`.github/workflows/release.yml`），填写 `version` 及可选的 `bundled_resource_version`（默认与程序版本相同）。
3. Workflow 校验本次提交的 `version.txt` 并等待同一提交的 push CI 通过：
   - 默认复用该 CI 已验证的 Windows 和 macOS 产物（保留 7 天）；产物缺失、过期或资源版本不同时自动调用 `build.yml` 重新构建打包。
   - 校验两个 ZIP 内的程序版本与资源版本并确认安装包存在，创建 Draft Release 并附加：
     - `UmamusumeAss-v{V}-win-x64-full.zip`
     - `UmamusumeAss-v{V}-win-x64-setup.exe`
     - `UmamusumeAss-v{V}-osx-arm64.app.zip`
4. 在 GitHub Release 页面核对资产与说明后正式发布。
