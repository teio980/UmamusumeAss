# 架构、构建与开发工具

## 模块分层

所有设备会话、截图、图像识别、OCR、任务队列、日常任务与育成自动化都在 C++ 原生核心 `UmaAssistantCore` 中执行；客户端只负责界面、设置编辑、模拟器发现/启动与应用更新。`Umamusume.CoreBridge` 是唯一的托管/原生边界，通过 `include/UmaAssistant/UmaCaller.h` 的版本化 C ABI（当前 `UMA_API_VERSION = 11`，52 个 C 导出）通信。

```text
UmamusumeWpfGui (Windows) / Umamusume.Avalonia (macOS / 跨平台)
  ├── Umamusume.AppCore        共享视图状态、设置与目录服务
  ├── Umamusume.UpdateCore     共享更新状态机、下载校验与缓存（+ Windows 更新器 / Umamusume.MacUpdater）
  └── Umamusume.CoreBridge ──► C ABI (UmaCaller.h) ──► UmaAssistantCore
                                                         ├── Connection / Device（ADB、截图、输入、断线监控）
                                                         ├── Resources / Vision（图像解码、模板匹配、OCR）
                                                         ├── TaskEngine / GameData（Hachimi v1 图引擎与本地数据库）
                                                         ├── GameTasks（日常任务、队列调度、恢复守卫）
                                                         └── Career / CareerDomain（通用育成运行时与各剧本模块）
```

关键边界约束：

- `CareerDomain` 只包含纯领域状态、观察值、语义意图和策略规则，不依赖 ADB、图像库、OCR 或 UI。
- C ABI 只跨界传递定宽数值、UTF-8 文本、不透明句柄和调用方缓冲区；每个句柄同一时间最多运行一个前景操作。
- 队列由原生 `TaskQueueRuntime` 拥有：客户端在启动前冻结配置快照一次性提交，普通任务失败继续队列，取消或设备断线停止队列并跳过剩余任务。
- `Umamusume.CoreBridge` 和命令行宿主禁止引用 WPF（由 `tools/TestArchitectureBoundary.ps1` 检查）。

## 客户端说明

- **Windows WPF (`src/UmamusumeWpfGui`)**：Windows 正式发布客户端。
- **Avalonia (`src/Umamusume.Avalonia`)**：macOS 正式发布客户端（亦支持跨平台运行），与 WPF 共用任务 profile JSON 字段和原生核心。macOS 配置保存在 `~/Library/Application Support/UmamusumeAss/`。设置页组件规范见 [ui-settings-design.md](ui-settings-design.md)。

## 构建、测试与打包

.NET SDK 版本由根目录 `global.json` 指定，CMake 预设见 `CMakePresets.json`。

### macOS (Apple Silicon)

VS Code 调试：直接选择仓库 `.vscode/launch.json` 中的 `macOS: Avalonia Debug (Release Core)` 按 F5，会自动构建 Release 原生核心、OCR worker 和回放工具并启动 Debug Avalonia 客户端。

```bash
# 原生核心与 CTest（含 Tesseract 对照套件，见 ocr.md）
cmake --preset osx-arm64 -DUMA_BUILD_TESTS=ON
cmake --build --preset osx-arm64 -j$(sysctl -n hw.ncpu)
ctest --test-dir build/osx-arm64 --output-on-failure -E "LiveBlueStacks" -j$(sysctl -n hw.ncpu)

# 托管测试
dotnet test tests/Umamusume.AppCore.Tests/Umamusume.AppCore.Tests.csproj -c Release
dotnet test tests/Umamusume.Avalonia.Tests/Umamusume.Avalonia.Tests.csproj -c Release
dotnet test tests/Umamusume.MacUpdater.Tests/Umamusume.MacUpdater.Tests.csproj -c Release
dotnet test tests/Umamusume.UpdateCore.Tests/Umamusume.UpdateCore.Tests.csproj -c Release

# 运行与打包 .app.zip
dotnet run --project src/Umamusume.Avalonia/Umamusume.Avalonia.csproj
./tools/package_macos.sh build/osx-arm64
./tools/verify_macos_package.sh dist/UmamusumeAss-osx-arm64.app.zip
```

### Windows (x64)

需要 Visual Studio 2022（MSVC x64）。

```powershell
# 原生核心与 CTest
cmake --preset msvc-debug
cmake --build --preset msvc-debug
ctest --preset msvc-debug -E 'ManagedBridgeTests|WpfGuiTests' --output-on-failure

# Release 构建、staging 与打包（ZIP + 安装包）
cmake --preset release -DUMA_BUILD_TESTS=ON
cmake --build --preset release --config Release
cmake --install build/release --prefix build/native-staging --config Release
./tools/package.ps1 -BuildInstaller -UseStagedNativeRuntime

# 离线回归与架构边界检查
pwsh -NoProfile -File tools/RunPhase5Tests.ps1
pwsh -NoProfile -File tools/TestArchitectureBoundary.ps1
```

## 命令行与离线回放工具

### 独立命令行宿主 (`tools/Umamusume.CoreBridge.IntegrationHost`)

纯 .NET 10 宿主，只引用 `Umamusume.CoreBridge`，可脱离 GUI 运行队列与校验：

```powershell
dotnet build tools/Umamusume.CoreBridge.IntegrationHost -c Debug `
  -p:NativeDllPath="$PWD/build/msvc-debug/src/UmaAssistantCore/Debug/UmamusumeCore.dll" `
  -p:FakeAdbPath="$PWD/build/msvc-debug/tests/Connection/Debug/UmaFakeAdb.exe"

$hostDll = 'tools/Umamusume.CoreBridge.IntegrationHost/bin/Debug/net10.0/Umamusume.CoreBridge.IntegrationHost.dll'
dotnet $hostDll catalog all
dotnet $hostDll validate-pipeline resource/hachimi/pipelines/mail_collection.json
dotnet $hostDll queue-run '<adb>' '127.0.0.1:5555' queue.json
dotnet $hostDll career-run '<adb>' '127.0.0.1:5555' settings.json
```

`queue-run` 进度和快照输出到 stderr，最终 JSON 结果输出到 stdout；退出码 `0` 表示全部任务成功，`1` 表示存在任务或队列失败，`2` 表示已取消。默认持久化用户目录为 `%LOCALAPPDATA%/UmamusumeAss/CoreHost`。

### 原生离线回放与场景包检查 (`uma_pipeline_replay`)

`uma_pipeline_replay` 直接链接生产 Hachimi 解析器、图引擎和 `CareerVisualResources`，不需要连接设备：

- **离线管线回放**：`uma_pipeline_replay <pipeline.json> <replay.json> [entry-task]`。`replay.json` 为 v1 格式（`version: 1`、`operationBudget`、`frames` 数组，每帧可提供 `matches` / `ocr` 及 `captureSucceeded` / `actionSucceeded` / `cancelled` / `imageChanged` / `hsvMatched` 标志），未提供的证据默认未命中。限制单文件 16 MiB、10,000 帧、100,000 次操作。
- **场景包检查**：`uma_pipeline_replay --inspect-career-package <manifest.json> [overlay-request.json]`。返回源文件、合并后的执行定义、任务顺序、`composition`（`scenario_chain`、`layouts`、`module_id`）及诊断信息，不修改资源文件；退出码 `0` 有效、`1` 无效。开发者工具编辑器通过该命令校验未保存的 JSON 缓冲。

对应测试脚本：`tools/TestPipelineReplay.ps1`、`tools/TestCareerPackageInspection.ps1`、`tools/TestHeadlessCommands.ps1`。
