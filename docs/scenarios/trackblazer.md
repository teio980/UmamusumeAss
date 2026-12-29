# Trackblazer 剧本补丁

补丁包：`resource/hachimi/climax/`，当前 `moduleType: builtin:climax`，`status: development`。
通用规则见 [剧本补丁规范](../scenario-patch-spec.md)。日服名 Make a New Track!! ~Climax Kaimaku~（MANT / クライマックス）。

以下规则来自 GameTora、uma.guide、umamusu.wiki（2026-12-24 查阅），**尚未用实机截图核对**。

## 与现有剧本（URA / Grand Masters / Grand Concert）的核心差异

| 维度 | URA | Grand Masters | Grand Concert | Trackblazer (`climax`) |
| --- | --- | --- | --- | --- |
| **目标体系** | 角色专属目标链（指定赛 / 粉丝数 / 分级赛次数） | 同 URA + 每年年末赛（GR / WBC / SWBC） | 同 URA + 5 场固定 Concert | **移除角色专属目标链**，全角色统一 4 阶段 **Result Pts**（攻略常称 Grade Points）积分目标（出道战 → 60 → 300 → 300，超额不结转） |
| 最终阶段 | URA 预选 → 半决赛 → 决赛（三场淘汰，须第一） | SWBC 后 5 回合训练 → Grandmasters 一场 | 资深 12 月后半 Grand Concert（Live，无决赛） | **Twinkle Star Climax** 3 场积分赛（每场前各有训练回合），按总 **Victory Points** 排名，单场未拿第一不会直接结束 |
| 参赛节奏 | 只在目标要求时参赛；连赛两场后自动延后第三场 | 同 URA（年末赛强制） | 同 URA（额外比赛无点数） | **高频参赛核心**（单局通常 25–40 场），刷 Grade Points、Shop Coins 与 Rival / VS 赛；连赛疲劳守卫仍需保留，但在目标临近截止时必须强制参赛 |
| 剧本货币与商店 | 无 | 8 欠片 → Insight Tree 吸收叡智 | 5 种 Performance Points → Lessons（3 选 1，学一张另两张作废） | 单货币 **Shop Coins**（按名次固定发放：1st=100、2-3rd=60、4-5th=30）→ **Special Shop**（多商品列表，买一件不作废其他，每 6 回合刷新，胜赛加 3 回合临时库存，随机 10–20% 折扣，每种物品上限 5 个） |
| 道具背包与使用 | 无 | 无 | 无 | **Training Goods / Items 背包**：商店买入后暂存背包，在训练/比赛前主动消耗（体力饮料、心情点心、解状态药、喇叭、负重、哨子、0% 失败护符、比赛锤、属性书、设施升级书） |
| 主界面布局 | 底部 3 键（Infirmary / Recreation / Races） | `four_button_command_row` + `four_button_main` | `four_button_command_row` + `four_button_main` | **已实机核对（2026-12-24）**：上半区（回合卡 / 阶段 / 目标 / Details / 体力 / 心情）与 **URA 完全一致**；回合卡下方新增黄色 **Result Pts** 面板；底部第二行是 **4 键**（Infirmary / Recreation / 锁定 `?` / Races），直接共用 `layouts/four_button_command_row/` |
| 属性上限 | 全 1200 | 1500 / 1400 / 1500 / 1300 / 1300 | 1600 / 1300 / 1300 / 1500 / 1300 | **速 1200 / 耐 1900 / 力 1200 / 根 1200 / 智 1500**（GameTora） |
| 角色隐藏事件 | 启用 | 启用 | 启用 | 禁用角色专属目标赛与隐藏事件 |

## 剧本规则摘要

### 1. Grade Points 目标链

- **Goal 1（出道年 6 月后半，回合 12）**：Make Debut 出道战。
- **Goal 2（出道年 12 月后半，回合 24）**：累计 **60 Grade Points**（泥地/受限适性角色如 Haru Urara 为 30）。
- **Goal 3（经典年 12 月后半，回合 48）**：再累计 **300 Grade Points**（受限适性角色为 200）。
- **Goal 4（资深年 12 月后半，回合 72）**：再累计 **300 Grade Points**。
- 主界面优先读取 Progress / After 旁的剩余积分。读不到时，用顶部 Result Pts 目标减去左侧年度已得积分，最低为 0。只有标题时缺口未知，超额积分不结转到下一阶段。

单场 1st 名次 Grade Points：G1 = 100、G2 = 80、G3 = 60、OP = 40、Pre-OP = 20。

### 2. Shop Coins 与 Special Shop

- 任意级别比赛按名次获得 Shop Coins：1st = 100、2nd–3rd = 60、4th–5th = 30、6th 及以下 = 0。
- 出道战后解锁 Special Shop；每 **6 回合**自动刷新；胜赛可追加持续 **3 回合**的临时库存；部分商品带 10–20% 折扣；每种道具最多持有 **5 个**。

### 3. Twinkle Star Climax（最终三连战）

- 3 场比赛（`climax_race_1`、`climax_race_2`、`climax_race_3`），每场之间保留训练回合（可用于最后吃道具与补属性）。
- 积分表：1st = 10 VP、2nd = 8 VP、3rd = 6 VP、4th = 4 VP、5–6th = 3 VP、7–9th = 2 VP、10–13th = 1 VP、14th+ = 0 VP。总分最高获胜。

## 框架复用与零重复设计

遵循 [剧本补丁规范](../scenario-patch-spec.md)，底包 `ura` 与公共流程一行不复制：

| 模块 | 复用方式 | 位置 |
| --- | --- | --- |
| 入口选剧本卡片 | 底包已登记 `climax` / `career.entry.scenario.climax_card` | `resource/hachimi/career/entry/profile.json` |
| 训练候选扫描与智能评分 | 直接复用 `Ura::UraTrainingFlowAdapter`（不重复实现扫描器） | `src/UmaAssistantCore/Career/Scenarios/BuiltinScenarios.cpp` |
| 回合推进、连赛计数、日历、事件、结算 | `ClimaxScenarioModule` 继承 `UraScenarioModule`，调用基类钩子 | `src/UmaAssistantCore/CareerDomain/Scenarios/Climax/ClimaxScenarioModule.{hpp,cpp}` |
| 剧本纯决策策略（零视觉依赖） | `ClimaxPolicy` 独立封装 Grade Points 节奏、Special Shop 评分、道具使用与 Climax 积分表 | `src/UmaAssistantCore/CareerDomain/Scenarios/Climax/ClimaxPolicy.{hpp,cpp}` |
| 剧本数据差异 | `manifest.json` 继承 `../ura/manifest.json`，仅覆盖差异文档 | `resource/hachimi/climax/{scenario,objectives,races}.json`、`events/events.json` |
| 事件数据库映射 | `SCENARIO_PACKAGE_IDS` 增加 `4: "climax"` | `tools/update-uma-database.py` |

### Shop 与 Training Items（2026-12-26 实机接入）

资源在 `screens/shop/`，决策在 `ClimaxScenarioModule`，商品表与评分在 `ClimaxPolicy.cpp` 的 `kItems`（名称和价格来自 umamusu.wiki 与 GameTora，评分是本项目自定的）。

| 画面 | 处理 |
| --- | --- |
| `climax_shop_notice`（解锁 / 上新弹窗） | 本回合没逛过就进 Shop，否则 Cancel |
| `climax_special_shop` | 先向下滚动读完整个列表，按硬币规划，再向上滚动勾选，最后 Confirm。已购商品沉到底部并显示 Purchased，见到它就不再往下读 |
| `climax_shop_confirmation` | 清单与勾选一致才 Exchange，否则 Cancel |
| `climax_exchange_complete` / `climax_items` | 点 `+` 选要用的道具，再 Confirm Use。属性书、羁绊、体力上限、设施类立即用；体力、心情、治疗按状态用；喇叭只在接下来是训练回合时用，且不叠加 |
| `climax_item_confirmation` | Use Training Items；播完动画回到来源画面 |

- **何时逛 Shop**：主界面硬币 ≥ 10，且硬币与上次离开时不同，或距上次已过 6 回合。
- **何时开背包**：`Training Items` 有数字角标，且已知库存里有当前该用的道具；接管育成时库存未知，会先打开看一次。
- **不买**：脚踝负重、护符、哨子（要先选好训练再用，训练页联动还没做）、荧光棒、猫粮、单项治疗药（不读取具体异常状态名）、150 以上的状态道具。锤子只在第 64 回合后买，用于 Twinkle Star Climax。
- **目标剩余积分**：读目标栏橙色的 "50 pts"（`scenario.text.grade_points_left`）；Tesseract 读不准整栏文字。
- 滑动时长在设备层默认乘 10（`swipe_duration_multiplier`），任务里写 120 实际是 1.2 秒。
- 道具页只处理第一屏（约 6 种），超出的还不会滚动。

## 已完成（框架骨架 + 主界面四键适配）

- `resource/hachimi/layouts/four_button_command_row/`：从 `four_button_main` 拆出共享的底部 4 键指令栏（`Infirmary` / `Recreation` / `?` / `Races`、`Rest` 标签模板、`career.infirmary.button` 区域）以及 3 键 `race_day`（`Skills` / `Race!` / `?`，横幅 x 356），供 Trackblazer / Grand Masters / Grand Concert 共同复用（零重复模板）。下移的训练页收益数字区域（`y 990`、`glyphRedMinimum: 190`）在 `layouts/shifted_training_gains`。Trackblazer 上半区直接沿用 URA（含 `Details` 按钮与倒计时/阶段/目标 OCR）。
- `resource/hachimi/climax/`：`manifest.json`（`builtin:climax`、`status: development`、引用 `four_button_command_row`）、`scenario.json`、`objectives.json`、`races.json`、`events/events.json`（`climax_tutorial` 通过 `ocrTitle` 识别并走底包 `event.choice_second` 选 "No, thank you." 跳过说明页）、`screens/event/profile.json`（替换 `scenario_event` 识别为 Trackblazer 标志 `templates/event/scenario_event_logo.png`）。
- `src/UmaAssistantCore/CareerDomain/Scenarios/Climax/`：`ClimaxPolicy.{hpp,cpp}`、`ClimaxScenarioModule.{hpp,cpp}`，已接入 `UmaAssistantClimaxScenario`、`UmaAssistantBuiltinScenarios` 与 `BuiltinScenarios.cpp`。
- `tools/update-uma-database.py`：`SCENARIO_PACKAGE_IDS` 映射 `4 -> "climax"`。
- 实机截图与回放测试：`testdata/hachimi/climax/captures/turn/career_main_20261224.png`、`event/scenario_event_tutorial_choice_20261225.png`、`race/race_day_debut_20261225.png`；`CareerRuntimeReplayTests`「Trackblazer main reads URA top bar with shared four-button command row」、「Trackblazer tutorial is recognized by title and skips the explanation」、「Four-button scenarios find the moved Race Day banner, Race and Skills buttons」（Vision + Tesseract 双路径验证）；`ScenarioPatchTests` 与 `ClimaxScenarioTests` 全部通过。

## 待补实机截图清单

截图统一放 `testdata/hachimi/climax/captures/`，每类画面至少保留一张 900×1600 实机图后，再按最小补丁原则写 `screens/` 和 `execution/`：

1. **Career Main（开局 Pre-Debut & 出道后）**：确认回合卡、阶段文字、Grade Points 目标栏位置、Shop Coins 显示位置，以及底部指令栏按钮布局（决定能否复用 `four_button_main` 或需单独补丁；确认 Infirmary / Recreation 是否存在或移位）。
2. **训练选择页（5 项预览）**：主收益沿用 `shifted_training_gains` 的 y 990。`screens/training/profile.json` 在 y 936–991 为五维和技能点配置橙色星框检测，框色占比达到 8% 时读取气泡并加到对应收益。2026-12-26 喇叭生效时的五张预览见 `captures/smart_runtime_20261226/`，Vision 和 Tesseract 回放均通过。尚未通过实际训练后的属性变化核对加法。
3. ~~**主线剧本事件**：Tutorial 对话框与左上角 Logo~~（已于 2026-12-25 实机核对并接入 `climax_tutorial` 与 `scenario_event_logo.png`）。
4. **Race List / Rival（VS）赛 / 赛后奖励**：Debut `race_day` 已于 2026-12-25 实机验证复用 `four_button_command_row`；2026-12-26 实机验证 Chukyo Junior Stakes 第一名结算。名次页左下为 Try Again，右下为 Next。奖励页显示粉丝和 Shop Coins，点击 Watch Concert 右侧的 Next 进入赛后事件。`screens/race/` 覆盖结算识别与点击，截图见 `captures/race/{result,reward}_1st_20261226.png`。Sirius Stakes 实机验证 Rival 胜利后依次出现对决页、奖杯、Received Result Pts、名次和奖励页（`captures/race/rival_*.png`）。对决页识别常驻 RIVAL 标记，奖杯和积分弹窗复用 Close 任务，每次关闭后重新检查结算画面。待补比赛列表的 Rival 标记和非第一名结算验证。
5. ~~**Shop 流程**~~（已于 2026-12-26 接入）；待补：打折商品、满 5 个时的样子，以及上新时的弹窗。
6. ~~**Training Items 流程**~~（已于 2026-12-26 接入）；待补：超过一屏的背包、训练页和比赛前的入口。
7. **Twinkle Star Climax 流程**：进入 Climax 提示、三场比赛之间的训练回合主界面、Climax 比赛日、单场结果页（含非第 1 名与 Victory Points 积分榜）、最终颁奖与 Complete Career 页（确认按钮与 Skill Pts 位置）。

## 后续代码项（截图就绪后）

1. **按赛道适性与赛程表挑最优可选比赛**：目前 `GetTrainingOverride` 输出 `optional_climax` / `grade_points` 意图，后续结合 `race_list` 卡片评分优先选高 Grade Points / Rival / 适配距离赛。
2. **训练前道具联动**：在 `UraTrainingFlowAdapter` 扫描结果后，结合 `IScenarioTrainingExtension` 或主界面上下文在多虹彩/夏合宿回合触发喇叭/负重/哨子组合。
3. **运行 `tools/update-uma-database.py --stages events`**：将 Trackblazer 剧本事件（`scenario_id: 4`）的 `package` 更新为 `"climax"` 并导入 `ocrTitle` 推荐选项。
