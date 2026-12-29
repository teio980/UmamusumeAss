# 资源、管线与恢复机制

自动化视觉资源位于 `resource/hachimi/`，基准分辨率为 **900×1600** 竖屏。测试用整屏截图统一放在 `testdata/hachimi/<scenarioId>/captures/`，不随安装包发布。

## 目录结构

```text
resource/hachimi/
├── pipelines/                  日常任务管线 JSON 与模板（pipelines/templates/）
├── common/
│   ├── date_changed/           全局异常弹窗模板（跨日 / 断线 / 闲置失效）
│   └── recovery/               按需页面脱困规则（recovery.json）
├── career/                     URA 共享育成流程（entry / modes / turn / training / event / skill / race / settlement / shared）
├── ura/                        URA 底包 manifest、剧本数据、目标/赛事/事件及独立育成目录
├── layouts/                    多剧本共用的界面布局补丁（见 scenario-patch-spec.md）
└── <scenarioId>/               其他剧本的差异补丁包（aoharu / climax / grand_concert / grand_masters）
```

## 维护脚本与通用规则

- **模板尺寸**：运行时模板必须是小尺寸裁图并配合精确 ROI，禁止放整屏截图（`CheckResourceReferences.py` 会拒绝面积 ≥ 300,000 像素的模板）；多组共用的小模板放在 `career/shared/templates/`。
- **检查引用**：增删或移动图片后运行 `python3 tools/CheckResourceReferences.py`，检查断链、大小写、无引用图片、意外重复、超大模板和目录套娃（CI 必跑）。
- **格式化 JSON**：编辑 Hachimi JSON 后运行 `python3 tools/FormatHachimiJson.py`，移除与加载器默认值相同的字段并统一短数组排版。
- **更新游戏数据库**：`python3 tools/update-uma-database.py`（支持 `--stages events` 等参数），`python3 tools/crawl-global-skills.py` 用于刷新技能目录。
- **任务继承**：同一文件内仅跳转不同的任务用 `"baseTask": "<name>"` 继承后再覆盖字段（显式 `[]` 或 `null` 清空继承值）。

## 日常任务管线 (`pipelines/`)

日常任务由原生 `TaskEngine` + `GameTasks` 执行，使用 Hachimi schema v1：

| 管线 | 作用 |
| --- | --- |
| `start_game.json` | 启动游戏并监控开屏、数据确认、活动跳过、公告关闭、公告详情 Back 直到 Home（专用 `StartupMonitor` 兼容格式，不走普通任务循环） |
| `mail_collection.json` | 领取礼物箱奖励 |
| `mission_collection.json` | 领取已完成任务奖励 |
| `shop.json` / `shop_task.json` | 商店探测与按配置购买（可由其他管线通过 `RunPipeline` 嵌套调用，无商店时正常返回） |
| `daily_race.json` | 日常赛（Moonlight Sho / Jupiter Cup，1–6 场；支持单场与 Multi-Race 切换、票数调整与 Daily Sale 关闭） |
| `team_race.json` | 团队竞技场（1–5 场，含可选商店分支） |

普通管线顶层包含 `name`、`schemaVersion: 1`、`referenceWidth: 900`、`referenceHeight: 1600`、`templates`、`tasks`、`timing` 及可选 `recovery`。加载器严格校验字段拼写，拒绝未知属性。

常用任务动作与识别字段：

- `algorithm`：`MatchTemplate`、`MatchTemplateColor`（几何相同但颜色区分状态时）、`MatchTemplateColorText`、`JustReturn` 等；支持 `templThreshold`、`roi`（`[x, y, w, h]`）、`timeoutMs`、`pollIntervalMs`、`scaleCandidates`。
- `action`：`ClickSelf`、`ClickRect` / `ClickSpecificRect`、`Swipe`、`Back`、`Wait`、`RunPipeline`、`TapToStart`、`Input`、`KeyEvent` 等。
- **重复定点空点**：`algorithm: JustReturn` + `action: ClickRect` + 四项 `specificRect`，支持 `repeat`（1–100，默认 1）与 `repeat_delay`（0–10000 ms，默认 0）。执行前及重复点击间不截图，由设备层校验分辨率与旋转方向；失败或取消立即中止。
- **嵌套管线**：`action: RunPipeline` 指定相对路径 `pipeline` 和可选 `entry`，完成后回到父任务的 `next` / `onErrorNext`。

## Career 育成资源 (`career/` 与 `ura/`)

Career 从 `resource/hachimi/<scenarioId>/manifest.json`（`uma.scenario.manifest.v2`）加载，其他剧本以 `ura` 为底包打补丁，合并规则和代码扩展点见 [scenario-patch-spec.md](scenario-patch-spec.md)。

### 代码与资源边界

- 入口、模式配置与运行交接由原生 `GameTasks` / `CareerFlowCoordinator` 拥有；策略、回合与剧本规则在 `CareerDomain`。
- `CareerTransitionPolicy` 声明每个动作的局部后继页面；运行中只扫描局部候选，仅首次无上下文恢复允许全量识别。
- JSON 只描述画面分类 `flow`、识别优先级、`order`、模板、ROI、阈值、重试和局部动作，不写跨回合策略。调用动作使用完整 `semanticId`（如 `rest.confirm`），业务判断依赖结构化状态和 `outcome`。
- 开发者工具展示合并后的任务列表，保存时回写原始 fragment 文件，不生成合并大文件。
- 智能训练提交前持久化待确认记录，恢复后须凭实际结果或回合证据消除，防止重启重复提交。

### 剧本选择页登记

剧本选择页在 `career/entry/profile.json` 的 `scenarioSelection.scenarios` 中查找目标剧本卡，匹配 `career/catalog.json` 中登记的 `career.entry.scenario.<scenarioId>_card`（截取剧本介绍文字中的橙色剧本名，ROI `[40, 1070, 820, 180]`，阈值 `0.85`，不受 logo 闪光动画影响）。未命中时点击透明右箭头 `scenario_select_right_arrow.png` 轮播切换（上限 `maxAdvanceAttempts: 8`）。

新增剧本入口：

1. 截取橙色剧本名保存为 `career/entry/templates/scenario/scenario_select_<scenarioId>_card.png`。
2. 在 `career/catalog.json` 登记 `career.entry.scenario.<scenarioId>_card`，在 `career/entry/profile.json` 的 `scenarioSelection.scenarios` 添加条目。
3. 将 900×1600 实机截图加入 `testdata/hachimi/ura/captures/scenario_select_20261022/` 及 `CareerRuntimeReplayTests`。

### 关键通用画面约定

- **`goal_not_reached_warning` / `insufficient_fans_warning`**：要求标题模板与复用的 `goal_not_reached_cancel.png` 同时命中，点 Cancel 后只确认返回 `career_main`。
- **`career_epithet`**：仅用 `MatchTemplateColorText` 匹配绿色背景上的 Epithet 标题（ROI `[360, 40, 180, 80]`，阈值 `0.9`），不依赖容易误读的 OCR 标题文字。
- **`rewards_collected`**：弹窗高度随奖励条数伸缩，标题 ROI `[250, 30, 400, 620]`（阈值 `0.96`），Close ROI `[250, 950, 400, 600]`（阈值 `0.9`），要求两者同时命中。
- **`race_runner`**：赛前属性与跑法统一只匹配右侧 Runners 局部小模板（ROI `[700, 1060, 180, 140]`，阈值 `0.88`，颜色文字匹配），重试成功检查复用同一组模板。
- **View Results**：点击后直接进入 `repeat: 2`、`repeat_delay: 150` 的定点空点节点，随后每轮通过 `successTasks` 检查 Next 与重试弹窗，未命中再补点，不依赖 TAP 模板。

## 恢复机制

### 全局异常弹窗守卫 (`common/date_changed/`)

`DetectGameRecoveryDialog` 负责识别并处理三类全局中断弹窗（模板均保留原始不透明背景和颜色，勿抠透明底）：

| 弹窗 | 模板文件 | 确认门槛 |
| --- | --- | --- |
| Date Changed（跨日） | `title.png`、`body.png`、`ok.png` | 连续两帧命中 |
| Connection Error（断线） | `err.png`、`titlescreen.png` | 连续两帧命中 |
| Session Error（闲置失效） | `session_error_title.png`、`session_error_body.png`、`session_error_title_screen.png` | 任一模板单帧命中即处理；仅标题或正文命中时按其位置推算居中按钮坐标 |

- 识别视图归一化到 900×1600 逐像素搜索，命中后把按钮坐标映射回设备尺寸；长等待期间每秒获取独立观察帧并立即释放，不替换待执行动作的帧凭据。
- 关闭弹窗后通过 StartGame 恢复到已确认的 Home，再重建流程：育成保留检查点与已学技能缓存，已确认购买和赛次保留，不确定的提交绝不重发。
- 测试覆盖：`GameRecoveryDialogTests`、`GameTaskTests`、`NativeTaskContextTests`。

### 按需页面脱困 (`common/recovery/recovery.json`)

正常运行时零开销；仅在必需任务超时且无 `onErrorNext`、或育成连续观察到未知画面时触发。管线通过顶层配置开启：

```json
"recovery": { "enabled": true, "scene": "home", "maxAttemptsPerTask": 2 }
```

单任务可用 `"recover": true/false` 覆盖。每轮最多按顺序尝试以下安全退出控件（复用已有模板，**禁止加入 OK / Confirm / Use / Purchase 等确认类控件**）：

| 规则 | 复用模板（相对 `resource/hachimi/`） |
| --- | --- |
| `dialog.cancel` | `career/turn/templates/goal_not_reached_cancel.png` |
| `dialog.close` | `pipelines/templates/start_game/rewards_collected_close.png` |
| `popup.skip` | `pipelines/templates/start_game/promo_skip.png` |
| `dialog.back` | `pipelines/templates/start_game/back.png` |
| `nav.back` | `career/skill/templates/career_skill_back.png` |

场景权限：`home`（邮箱/任务/商店）允许 Back 键与重启，`race`（日常/竞技场）禁 Back 键、允许重启，`career-entry` 允许 Back 键、不重启，`career` 两者皆禁且要求两帧稳定（`stableCheckMs`）才发一次点击。每条规则单次脱困最多点 `maxTapsPerRule` 次。帧归一化到 900×1600 后 1/3 缩放粗搜 + 原尺寸精炼 + 棕色文字校验。测试标签 `[ScreenRecovery]`，见 `tests/GameTasks/ScreenRecoveryTests.cpp`。

## 独立育成离线目录

运行时不访问网络，以下目录为离线快照：

- **赛程目录 (`ura/independent_training/races.global.json`)**：376 条国际服赛事，来源 `uma.guide/agenda-planner/`，按年份标签、半月槽位、页码与可见行映射。
- **技能目录 (`resource/uma/database/global/skills.json`)**：725 条技能（448 Normal / 152 Rare / 125 Unique，由 `tools/crawl-global-skills.py` 从 `gacha-data.com` 与 `umamusu.wiki` 交叉汇总）；其中 579 条带有效 SP 消耗可选，早期已实机验证的 223 条保留静态结果行回退，其余走名称搜索 + OCR。
