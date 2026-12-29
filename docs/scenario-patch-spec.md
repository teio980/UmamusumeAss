# 剧本补丁规范

除 URA 外，其他剧本都以 URA 为底包打补丁。**补丁包只放与 URA 不同的部分，底包一行都不改。**
本规范说明补丁包的结构、合并规则、代码扩展点和验收要求。实现位于
`CareerVisualResources::LoadProfiles`（资源合并）、`Career/Scenarios/BuiltinScenarios.cpp`（模块注册），
规则由 `tests/Career/ScenarioPatchTests.cpp` 固定。

## 1. 目录结构

```
resource/hachimi/
├── career/                     共享流程 = URA 底包（补丁不得修改）
├── ura/manifest.json           底包 manifest
├── layouts/<layoutId>/         多个剧本共用的界面布局（见 2.1）
└── <scenarioId>/               一个剧本一个补丁包
    ├── manifest.json           必需："extends": "../ura/manifest.json"
    ├── scenario.json           可选：只写与 URA 不同的字段（JSON merge patch）
    ├── objectives.json         可选：按 objectiveId 增改 / 删除 URA 目标
    ├── races.json              可选：按 raceId 增改 / 删除 URA 比赛
    ├── events/events.json      可选：按 eventId 增改 / 删除 URA 事件（ocrTitle 指定的选项会导入事件数据库作推荐）
    ├── catalog.json            可选：剧本新增素材
    ├── screens/<flow>/profile.json     可选：新增 / 替换 / 删除画面
    ├── screens/<flow>/execution.json   可选：新增 / 替换执行任务
    └── templates/              剧本自己的模板图
```

剧本 id 与剧本选择页一致：`aoharu`（Unity Cup）、`climax`（Trackblazer）、`grand_concert`（Grand Concert）、
`grand_masters`（Grand Masters）。四个剧本的骨架包已建好；`grand_masters` 已有剧本模块骨架与资源补丁，进度见 [Grand Masters](scenarios/grand-masters.md)；`grand_concert` 已有剧本模块与资源补丁，见 [Grand Concert](scenarios/grand-concert.md)；`climax` 已有剧本数据与模块骨架，见 [Trackblazer](scenarios/trackblazer.md)；`aoharu` 已有剧本数据与模块骨架，见 [Unity Cup](scenarios/unity-cup.md)。

### 只写差异

补丁里不复制底包内容，按改动大小选最小的操作：

| 改动 | 用法 |
| --- | --- |
| 数值读取位置变了 | profile 的 `extendOcrRegions` |
| 按钮位置或大小变了 | execution 的 `overrides` 只替换对应任务；模板放 `templates/<flow>/`，同尺寸的模板直接引用底包路径 |
| catalog 区域变了 | catalog 的 `overrides` 只替换那个 region |
| 画面某阶段换了外观（如标题文字） | profile 的 `extendTemplates` 加备选识别模板 |
| 识别本身变了 | 才整体替换画面（`overrides`） |
| 目标、比赛、事件 | 按 id 增改，用 `removes` 删底包条目 |
| 剧本定义 | 只写不同字段（merge patch） |

## 2. manifest

```json
{
  "schema": "uma.scenario.manifest.v2",
  "schemaVersion": 2,
  "scenarioId": "aoharu",
  "displayName": "Unity Cup",
  "status": "development",
  "extends": "../ura/manifest.json",
  "moduleType": "builtin:ura",
  "screens": ["screens/team_race/profile.json"],
  "execution": ["screens/team_race/execution.json"],
  "resourceCatalog": "catalog.json",
  "definition": "scenario.json",
  "events": "events/events.json"
}
```

| 字段 | 规则 |
| --- | --- |
| `extends` | 指向底包 manifest（相对本文件）。链最长 4 层，出现循环直接报错。 |
| `scenarioId` | 本剧本 id。剧本选择页按它找卡片 `career.entry.scenario.<id>_card`。 |
| `status` | `"development"` 时界面显示「开发中」并提示只用于测试（仍可运行，方便测入口和已完成的补丁）；做完后删掉这一行。 |
| `moduleType` | `builtin:<moduleId>`，选择运行哪个剧本模块和训练流程。省略时沿用底包的，底包也没有则用 `scenarioId`。 |
| `layouts` | 可选：共享布局文件列表（见 2.1）。只有补丁层能写，底包不能。 |
| `screens` / `execution` | 只列本补丁的文件，追加在底包之后加载；可以是空数组。 |
| `resourceCatalog` | 只列本补丁的 catalog，叠加在底包 catalog 上。 |
| `definition` | 按 JSON merge patch 叠加：对象逐层合并，数组整个替换，`null` 删除字段。只写与底包不同的字段。 |
| `objectives` / `races` / `events` | 按 id（`objectiveId` / `raceId` / `eventId`）合并：先删 `removes` 列出的底包条目，同 id 的条目原位替换，新 id 追加在末尾。删除底包没有的 id、条目缺 id 都报错。其他顶层字段以补丁为准。 |
| 所有剧本文档 | 文档里的 `scenarioId` 必须是声明它的那一层的 id。不写就沿用底包。 |
| `dataVersion` | 沿用离补丁最近的一层。 |

### 2.1 共享布局

几个剧本的界面布局相同（如 Grand Masters 和 Grand Concert 的主界面）时，把相同的部分放进
`layouts/<layoutId>/`，各剧本在 manifest 里用 `"layouts"` 引用，不要复制。

```json
{
  "schema": "uma.scenario.layout.v1",
  "schemaVersion": 1,
  "layoutId": "four_button_main",
  "screens": ["screens/turn/profile.json"],
  "execution": ["screens/turn/execution.json"],
  "resourceCatalog": "catalog.json"
}
```

| 规则 | 说明 |
| --- | --- |
| 加载位置 | 每个布局作为一层补丁，插在引用它的剧本层**下面**：先底包，再布局，最后剧本自己的补丁，所以剧本补丁仍可再覆盖布局。 |
| 内容 | 只能有 `screens` / `execution` / `resourceCatalog`；写剧本文档（`definition` 等）、`scenarioId`、`extends`、`moduleType` 都报错。同一布局列两次报错。 |
| profile | 布局里的 profile 写 `"layoutId"`（不写 `scenarioId`），其余规则与补丁 profile 相同。 |
| 剧本链 | 布局不计入 `GetScenarioChain()`，单独列在 `GetLayoutChain()` 和包检查的 `composition.layouts`。 |
| 什么放布局 | 只放多个剧本都实机验证过相同的位置和模板；只有一个剧本有的（剧本标题、剧本数值、剧本弹窗）留在剧本包里。 |

现有布局：

| 布局 | 使用者 | 内容 |
| --- | --- | --- |
| `shifted_training_gains` | `aoharu`、`climax`、`grand_masters`、`grand_concert` | 训练页收益数字下移到 y 990（描边更粗，`glyphRedMinimum: 190`） |
| `four_button_command_row` | `climax`、`grand_masters`、`grand_concert` | 底部四键指令栏（Infirmary / Recreation / 剧本按钮 / Races）、`Rest` 标签模板、医务室区域（`career.infirmary.button`）与三键 Race Day（Skills / Race! / 剧本按钮，横幅在 x 356） |
| `four_button_main` | `aoharu`、`grand_masters`、`grand_concert` | 上移的主界面顶栏（回合卡 / 阶段 / 目标 / 缩小版 `Details`）。后两者叠在 `four_button_command_row` 之上；`aoharu` 的底部沿用 URA 三键 |

## 3. 画面 profile

补丁 profile 的 `scenarioId` 必须写本剧本 id（写 `ura` 会报错）。补丁可用下面四种操作，
**任何未声明的同名冲突都会报错**，不会悄悄覆盖底包。

```json
{
  "scenarioId": "aoharu",
  "overrides": ["career_main"],
  "removes": ["finale_race_list"],
  "screens": [
    {"screenId": "aoharu_team_race", "recognition": {...}, "actions": [...]},
    {"screenId": "career_main", "recognition": {...}, "actions": [...]}
  ],
  "extendActions": [
    {"screenId": "career_main", "actions": [{"semanticId": "action.team_race", "task": "aoharu_open_team_race"}]}
  ]
}
```

| 操作 | 规则 |
| --- | --- |
| 新增画面 | `screens` 里出现底包没有的 `screenId`。新画面 id 用 `<scenarioId>_` 前缀。 |
| 剧本弹窗 | 新画面写 `"interrupt": true`：它按确认对话框处理，执行唯一的动作，之后按回合结果继续。决策要变时由剧本模块的 `GetScreenIntent` 覆盖。 |
| 弹窗出现的位置 | `"appearsWith": [...]`：候选里有其中任一画面时一起识别它，默认 `["career_main"]`；例如年末赛结果页写 `["race_result"]`。 |
| 弹窗之后 | `"next": [...]`：执行动作后，除回合结果外还等待这些画面；例如比赛日 → Race Details → `race_runner`，把补丁画面接回底包流程。 |
| 列表行 | `"rows"`：可滚动列表里重复的行。`template` 是每行都有的标签（锚点），`roi` 是锚点能完整出现的范围，`pitch` 是行距，`anchorY` 是写坐标时参照的那一行锚点的 y；行内 `ocrRegions` 和 `actions[].point` 按参照行写，识别时随每行实际位置平移，所以列表停在哪都能读。id 里的 `{row}` 换成从上到下的行号，如 `scenario.text.shop_item_{row}_title`、`shop.item_{row}`。例：Trackblazer 的 Shop。 |
| 留在本画面的动作 | 动作写 `"staysOnScreen": true`（如滚动）：执行后再次看到同一画面就算完成。`rows` 的点击默认如此。 |
| 整体替换 | `screenId` 必须同时写进 `overrides`。替换后的画面完全来自补丁，模板路径相对补丁 profile 解析；需要底包模板时写相对路径，如 `../../../career/turn/templates/x.png`。`overrides` 里列了但没替换、或底包没有该画面，都报错。 |
| 删除画面 | 写进 `removes`。底包没有该画面时报错。 |
| 追加动作 | `extendActions` 按 `semanticId` 给底包画面加动作或替换同名动作，画面的识别不变。动作只引用任务名，不涉及路径。 |
| 移动读取区域 | `extendOcrRegions` 按 `semanticId` 替换底包画面的 OCR 区域或新增区域，画面的识别不变。剧本只是挪了数值位置时用它，不要整体替换画面。 |
| 备选识别模板 | `extendTemplates` 给底包画面的 `recognition.templates` 追加备选模板，任一命中即可；路径相对补丁 profile 写，加载时换算到底包画面的目录。识别区域、阈值和 `requiredTemplate` 沿用底包。 |
| profile 选项 | `screens` 以外的键（如 `scenarioSelection`）按 JSON merge patch 叠加：对象逐层合并，数组整个替换。 |

合并顺序：先底包全部 profile，再按补丁 manifest 列出的顺序处理每个补丁 profile；
同一个 profile 内先 `removes`，再 `screens`（新增/替换），最后 `extendActions`、`extendOcrRegions`、`extendTemplates`。
画面优先级仍由 `recognition.priority` 决定，与来源无关。

不提供"局部修改识别参数"的操作：要改识别就整体替换这个画面，避免路径和阈值来源混在一起。

## 4. 执行 fragment

补丁 fragment 与底包同格式。新任务名用 `<scenarioId>_` 前缀。替换底包任务时，在 fragment 顶层写
`"overrides": ["任务名"]`；没声明的同名任务报错。被替换的任务保留在原来的执行顺序位置。
`overrides` 是补丁专用键，加载时会先去掉，再交给通用 pipeline 加载器。
任务继承（`extends`）只在同一个 fragment 内有效，不能继承底包 fragment 的任务；需要时复制过来。

## 5. catalog

补丁 catalog 与底包同为 schema v1。新素材 id 用 `career.<scenarioId>.*` 前缀；剧本卡片
`career.entry.scenario.<id>_card` 已在底包里。替换底包的 asset / region / collection 时把 id 写进顶层
`"overrides"`；没声明的重名、声明了但底包没有、声明了但没定义，都报错。补丁 collection 的 `root`
相对补丁 catalog 所在目录解析。

## 6. 代码扩展点

剧本补丁分两步上线：

1. **纯资源补丁**：`moduleType` 保持 `builtin:ura`，直接用 URA 模块运行补丁后的画面和任务。
   适合只有画面差异、决策逻辑不变的部分。
2. **剧本模块**：需要剧本自己的决策时，新增模块并把 `moduleType` 改成 `builtin:<scenarioId>`。

### 文件位置

```
src/UmaAssistantCore/
├── CareerDomain/Scenarios/<Id>/<Id>ScenarioModule.{hpp,cpp}   决策：继承 UraScenarioModule
├── Career/Scenarios/<Id>/<Id>TrainingExtension.{hpp,cpp}      识别：实现 IScenarioTrainingExtension（需要时）
└── Career/Scenarios/BuiltinScenarios.cpp                      在这里注册模块和训练流程
```

CMake：新增 `UmaAssistant<Id>Scenario`（domain）和 `UmaAssistant<Id>Career`（visual）两个库，
并加到 `UmaAssistantBuiltinScenarios` 的链接里。

### 剧本模块

```cpp
class AoharuScenarioModule : public UraScenarioModule
{
public:
    std::string GetScenarioId() const override { return "aoharu"; }
    std::string GetDisplayName() const override { return "Unity Cup"; }

    void OnObserve(CareerState& state, const CareerObservation& observation) override
    {
        UraScenarioModule::OnObserve(state, observation);   // 先跑底包
        // 再读剧本自己的数值，存在本类成员里
    }
    std::optional<ActionIntent> GetScreenIntent(const CareerState&, const CareerObservation& o) const override
    {
        if (o.screenId == "aoharu_team_race")
            return ActionIntent::MakeScenarioAction("team.start", "Start the scheduled team race.");
        return std::nullopt;
    }
    void ScoreTrainingCandidates(const CareerState&, std::vector<TrainingCandidateEvidence>& c) const override
    {
        // 按 scenarioValues 或本类状态设置 scenarioScoreBonus
    }
};
```

| 扩展点 | 用途 |
| --- | --- |
| 继承 `UraScenarioModule` | URA 的目标、比赛、决赛逻辑全部复用；内部状态是 `protected`，覆盖时先调用基类。 |
| `IScenarioModule::GetScreenIntent` | 补丁新增的画面由剧本处理。主流程每观察到一个画面都先问剧本，返回动作就执行，否则走通用处理。 |
| `IScenarioModule::RecommendEventOption` | 事件的最佳选项取决于剧本自己的状态时，返回选项序号（从 1 开始）；空值沿用事件库推荐，用户设置始终优先。例：Grand Masters 的女神选择。 |
| `ActionIntent::MakeScenarioAction(semanticId)` | 在当前画面执行 profile 里这个 `semanticId` 的动作。从普通画面（如 Career Main）出发、URA 没有约定时，按回合去向确认过渡，剧本弹窗（`interrupt`）随之加入候选。 |
| `scenario.flag.<name>` 颜色区域 | 区域里 `colorMin`..`colorMax`（RGB，含端点）的像素占比 ≥ `minRatio` 时为真，写入 `CareerObservation::scenarioFlags[<name>]`。不做 OCR，适合每次观察都读的标记，如红色 "!" 徽标。 |
| `scenario.text.<name>` OCR 区域 | 读文字（按行、行内从左到右）写入 `CareerObservation::scenarioTexts[<name>]`，由剧本模块解释。`scenario.*` 区域在过渡观察中也会读取。例：Grand Concert 的 Lessons 商店。 |
| `IScenarioModule::ScoreTrainingCandidates` | 训练扫描完成后、策略决定前调用；设置 `scenarioScoreBonus`，直接加到 URA 智能训练的总分上（分项记在 `TrainingScoreBreakdown::scenarioBonus`）。 |
| 训练收益加成气泡 | 在 `training_selection` 用 `extendOcrRegions` 声明 `training.<属性>_bonus`（`speed`…`skill_points`）。扫描器默认按粉红边框判断有无气泡，边框是别的颜色时在区域里写 `colorMin` / `colorMax` / `minRatio`（如 Trackblazer 的橙色、Unity Cup 的蓝色），有则把 "+N" 加到该收益上，记在 `TrainingCandidate::displayedBonusGains`。不需要剧本代码。 |
| `IScenarioTrainingExtension::Enrich` | 训练扫描后读取剧本专属画面数值，写入 `TrainingCandidateEvidence::scenarioValues`。注册训练流程时传给 `UraTrainingFlowAdapter`。 |
| 剧本状态 | 存在剧本模块自己的成员里（`CareerState` 不放剧本专属字段）。 |

注册：

```cpp
// BuiltinScenarios.cpp
if (!registry.HasModule("aoharu")) CareerDomain::AoharuScenarioModule::Register();
...
registry.Register("aoharu", [](auto resources) {
    return std::make_shared<Ura::UraTrainingFlowAdapter>(resources, std::make_shared<AoharuTrainingExtension>());
});
```

### 现在还没接上的

- `IScenarioTrainingExtension::Enrich` 只在五个训练都扫描完之后调用一次，读的是当时的画面。
  如果剧本数值要在逐个预览训练时读取（每个训练各不相同），需要把钩子接进
  `UraTrainingVisualScanner` 的逐个预览循环；第一个需要它的剧本负责接入。
- 剧本专属任务设置约定存放在任务设置的 `scenarioOptions.<scenarioId>` 下，界面放在「剧本」标签页；
  第一个需要设置的剧本负责接到 `NativeCareerTaskRunner::ParseSettings` 和两个界面。
- 资源补丁阶段（`builtin:ura`）的 `CareerState::scenarioId` 和日志里显示的是模块 id `ura`。

## 7. 界面

剧本列表来自 `career/entry/profile.json` 的 `scenarioSelection.scenarios`。选择剧本只把任务的
`manifestPath` 改成 `resource/hachimi/<id>/manifest.json`。`status` 为 `development` 时下拉框显示「开发中」，
设置里提示后续育成仍按 URA 运行，但允许运行以便测试；manifest 不存在时阻止运行。

## 8. 验收

- URA 的全部现有测试必须保持通过：补丁不改底包的硬性标准。
- `ScenarioPatchTests` 固定合并规则；骨架用例检查每个剧本包都能合成到 URA 上。
- 剧本的 ADB 实机截图放 `testdata/hachimi/<scenarioId>/captures/`，每个新增或替换的画面至少一张回放截图。
- 开发者工具的包检查（`InspectCareerPackage`）输出 `composition`：`scenario_chain`、`layouts`、`module_id`，
  以及每个画面最终来自哪个 profile，用来核对补丁实际生效的内容。

## 9. 新剧本清单

1. 剧本选择页卡片已登记（见 `career-training-resources.md`）。
2. 在 `resource/hachimi/<id>/` 补齐与 URA 不同的画面、任务、素材和剧本文档，每个画面都有实机截图。
3. 需要剧本逻辑时：新增模块和库，注册到 `BuiltinScenarios.cpp`，把 `moduleType` 改成 `builtin:<id>`。
4. 加回放测试，跑完全部测试。
5. 删掉 manifest 里的 `"status": "development"`，界面不再显示「开发中」。

## Complete Career 页

底包 `complete_career_entry` 有两个动作：`career.open`（完成培育）和 `skills.open`（打开技能）。普通推进一律走 `career.open`，
执行前由技能流程（`CareerSkillLearningFlow::RunBeforeCompleteCareer`）先买完配置里还没买的技能，Skill Pts 从这一页的
`skill.points` OCR 区域读。按钮位置不同的剧本用执行 `overrides` 替换两个任务，用 `extendOcrRegions` 改 `skill.points`。
这一页和之前的 `goal_incomplete` 不开启结算模式，结算从点了 Complete Career 后的 `complete_career` 开始，
所以从这里还能进技能页和剧本菜单。
