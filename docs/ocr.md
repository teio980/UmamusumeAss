# OCR（macOS Vision 与 Tesseract）

| 调用 | 引擎 |
| --- | --- |
| `WindowsOcrRecognizer`（任务文字、截图 OCR、预处理图像） | macOS：`MacVisionOcr.mm`（Apple Vision 高精度模式）；其他平台：`WindowsOcrRecognizer.cpp`（Tesseract） |
| `NumericOcrBatch` → `UmaNumericOcrWorker`（训练增益、失败率、倒计时） | 所有平台：Tesseract，模型位于 `resource/tessdata` |

## 约束

- macOS 文字识别每张图只跑一次原尺寸识别；矮于 200 像素且无结果时，放大并留边再试一次。不要对所有小图先放大，孤立数字会读不出。
- 纯色图直接返回空结果。
- 倒计时等描边数字以数字 OCR 为准（Vision 会把 11 读成 17）；数字识别未返回任何读数对象时才退回文字结果。
- 新的可执行文件首次使用 Vision 时，系统准备模型约需 40–80 秒，之后很快。识别器创建时会在后台预热，准备完成前的识别请求会等待；指定 CPU 或 GPU 不能避免。
- `CareerObservationReader` 中的心情回退和放宽的技能页判定只用于 Tesseract（`UMA_TEXT_OCR_TESSERACT`，定义在 `WindowsOcrRecognizer.hpp`；不要改用 `__APPLE__` 判断，否则 Mac 上测不到）。macOS 读字更全，启用后会把训练页误判为技能页。
- `UmamusumeCore.dylib` 与 `UmaNumericOcrWorker` 必须取自同一次构建。

## 新增识别区域的规则

Vision 能读出很多 Tesseract（Windows）读不出的字，因此“Mac 上能读”不代表 Windows 上能读。按顺序选择方案：

1. 标签、按钮、状态：不读字，用颜色（`scenario.flag.*` 的 `colorMin` / `colorMax` / `minRatio`）或模板图。
2. 数字：`scenario.value.*` + `numericRoi`，两个平台都走 `NumericOcrBatch`。
3. 普通文字（歌名、说明）：才用文字识别。框住整行或整个标签，不要切到半个字，也不要框进按钮边缘或图标。

## 推送前在 macOS 上跑 Tesseract 验证

`CareerTestsTesseract` 用 Tesseract 重跑全部 Career 测试（测试名前缀 `Tesseract: `），`ctest` 默认包含：

```bash
cmake --build --preset osx-arm64
ctest --preset osx-arm64 -R "^Tesseract: " -j 8
```

普通测试通过而 `Tesseract: ` 测试失败，说明改动会在 Windows 上出错。截图解码与编译器差异仍只有 Windows CI 能测到；GameTasks 等其他测试目标没有 Tesseract 版本。

## 回归标签

`[MacOcr]`、`[OcrCorpus]`、`[OcrIntegration]`、`[NativePerceptionParity]`。
