# macOS OCR

| 调用 | 引擎 |
| --- | --- |
| `WindowsOcrRecognizer`（任务文字、截图 OCR、预处理图像） | Mac：`MacVisionOcr.mm`，Apple Vision 高精度模式；其他平台：`WindowsOcrRecognizer.cpp`，Tesseract |
| `NumericOcrBatch` → `UmaNumericOcrWorker`（训练增益、失败率、倒计时） | 所有平台：Tesseract，模型为 `resource/tessdata` |

## 约束

- Mac 文字识别每张图只跑一次原尺寸识别；矮于 200 像素且无结果时，放大并留边再试一次。不要对所有小图先放大，孤立数字会读不出。
- 纯色图直接返回空结果。
- 倒计时等描边数字以数字 OCR 为准（Vision 会把 11 读成 17）；数字识别未返回任何读数对象时才退回文字结果。
- 新的可执行文件首次使用 Vision 时，系统准备模型约需 40–80 秒，之后很快。识别器创建时会在后台预热；准备完成前的识别请求会等待。指定 CPU 或 GPU 不能避免。
- `CareerObservationReader` 中的心情回退和放宽的技能页判定只用于 Tesseract 平台。Mac 读字更全，启用后会把训练页误判为技能页。
- `UmamusumeCore.dylib` 与 `UmaNumericOcrWorker` 必须取自同一次构建。

## 回归

测试标签：`[MacOcr]`、`[OcrCorpus]`、`[OcrIntegration]`、`[NativePerceptionParity]`。
