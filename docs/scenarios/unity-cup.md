# Unity Cup 剧本补丁

补丁包：`resource/hachimi/aoharu/`，当前 `moduleType: builtin:aoharu`，`status: development`。
通用规则见 [剧本补丁规范](../scenario-patch-spec.md)。日服名 アオハル杯（Aoharu Hai），国际服全名 Unity Cup: Shine On, Team Spirit!，GameTora 剧本 id 为 2。

以下规则来自 GameTora（页面 2026-07-20 更新）和 umamusu.wiki（2026-10-12 修订），2026-12-27 查阅，除「实机核对」一节外**尚未用实机截图核对**。

## 与 URA 的区别

| 项目 | URA | Unity Cup (`aoharu`) |
| --- | --- | --- |
| 目标 | 角色专属目标链 | **不变**，沿用角色目标，底包 `objectives.json` 原样继承 |
| 最终 | URA 预选 → 半决赛 → 决赛 | Unity Cup 决赛（资深 12 月后半，对 Team Zenith）之后**仍有 URA Finale**（wiki：决赛后 6 个额外回合），底包 `finalSeries` 原样继承 |
| 团队赛 | 无 | 5 轮 Unity Cup：出道 12 月后半（24）、经典 6 月后半（36）、经典 12 月后半（48）、资深 6 月后半（60）、资深 12 月后半决赛（72）。每轮 5 场（短 / 英 / 中 / 长 / 泥地），每场最多 3 人，**5 场赢 3 场**算本轮胜。输了降联赛排名，不结束育成 |
| 对手选择 | 无 | 每轮给 3 支队，最强的在最上面。Tazuna 按项目给胜率标记，攻略建议至少 3 项有把握。第 4 轮满足联赛排名 10 以上、Team Rank A 以上、至少一次 Extreme Spirit Burst 时会出现精英队 |
| 队伍 | 无 | 训练员 + 卡组里的支援卡（不含友人卡）；Haru Urara、Rice Shower、Matikanefukukitaru、Taiki Shuttle 剧情加入；每轮团队赛后随机加人 |
| 队名 | 无 | 出道年 9 月后半（18）选队名，名字对应的角色必须是训练员或卡组里的卡；没有剧本关联角色时默认 Team Carrot。决赛胜利给队名对应的金技能 |
| Team Rank | 无 | G/F、E/D、C/B、A、S、S+（S+ 是 2026-07 更新加的）。没查到具体阈值 |
| 训练设施等级 | 按使用次数升级 | **不再按使用次数**，按该属性的 Team Rank 决定：G/F = 1、E/D = 2、C/B = 3、A = 4、S = 5。输一轮就升不到 5 级 |
| Unity Training | 无 | 队员带图标出现在训练里，可在任意设施一起训练，给队员全属性。每次填 1/4 个 Spirit 槽，满了下一次一起训练触发 **Spirit Burst**（白色火焰）。每个队员一次普通 Burst，之后可以再触发一次 **Extreme Spirit Burst**（紫色图标，0% 失败率、提高属性和上限、给 Ignited Spirit Hint） |
| 特殊训练 | 友情训练 | 同一设施 ≥ 2 个火焰时训练员也拿到额外属性；剧本关联卡每项再 +1 |
| 属性上限 | 全 1200 | 速 1300 / 耐 1300 / 力 1300 / 根 1300 / 智 1800（GameTora 和 wiki 一致；Extreme Burst 还会提高队员上限） |
| 禁用卡 | — | SSR Team Sirius、R Director Akikawa |

攻略之间的冲突：智力 Spirit Burst 的体力消耗（GameTora 的更新说明写已经取消，wiki 的旧文还写额外消耗）、打败 Zenith 后 URA 决赛出现 Little Cocon / Bitter Glasse 是否还要求 S 级（只有 GameTora 写了）。

### Spirit Burst 收益（GameTora，普通卡）

| 训练 | 训练员所得 |
| --- | --- |
| 速 | 速 15、力 7、技能点 5 |
| 耐 | 耐 15、根 7、技能点 5 |
| 力 | 力 15、耐 7、技能点 5 |
| 根 | 根 15、速 3、力 3、技能点 5 |
| 智 | 智 15、速 2、技能点 5，回复体力 |

剧本关联卡更高（速训练：速 20、力 10、技能点 10）。Burst 次数还决定资深 11 月后半事件 "Team Zenith Declares War" 的 Hint：4–9 次白色 Lv1，7–9 次白色 Lv3，10–12 次金色 Lv1，13 次以上金色 Lv3。

## 实机核对

- **Tutorial**（2026-12-29）：第一回合后的 Main Scenario Event，和其他剧本一样是两个选项、没有 Event Effects 按钮。`events/events.json` 的 `aoharu_tutorial` 用 `ocrTitle` 按标题 "Tutorial" 识别，点第二项 "No, thank you." 跳过说明页。截图 `testdata/hachimi/aoharu/captures/event/scenario_event_tutorial_choice_20261229.png`，回放测试「Unity Cup tutorial is recognized by title and skips the explanation」。
- **剧本标志**：`screens/event/profile.json` 把 `scenario_event` 的识别模板换成左上角的 Unity Cup 标志 `templates/event/scenario_event_logo.png`，无选项的剧本事件走 `event.advance` 推进（还没有无选项画面的实机截图）。

## 框架复用

遵循 [剧本补丁规范](../scenario-patch-spec.md)，底包 `ura` 与公共流程一行不复制：

| 模块 | 复用方式 | 位置 |
| --- | --- | --- |
| 入口选剧本卡片 | 底包已登记 `career.entry.scenario.aoharu_card` | `resource/hachimi/career/catalog.json` |
| 角色目标、URA Finale、回合、连赛、事件、结算 | `AoharuScenarioModule` 继承 `UraScenarioModule`，不覆写目标和比赛钩子 | `src/UmaAssistantCore/CareerDomain/Scenarios/Aoharu/AoharuScenarioModule.{hpp,cpp}` |
| 训练扫描和评分 | 暂时直接用 `Ura::UraTrainingFlowAdapter`；Unity Training 图标要等 `IScenarioTrainingExtension` | `src/UmaAssistantCore/Career/Scenarios/BuiltinScenarios.cpp` |
| 纯规则（不看画面） | `AoharuPolicy`：团队赛日程、Team Rank 解析与设施等级、对手选择、Unity Training 加分 | `src/UmaAssistantCore/CareerDomain/Scenarios/Aoharu/AoharuPolicy.{hpp,cpp}` |
| 剧本数据 | `scenario.json` 是 merge patch，只加 `unityCup` / `teamRank` / `teamName` / `spiritBurst` / `statCaps`；目标和比赛不需要补丁文件 | `resource/hachimi/aoharu/` |
| 事件数据库 | `SCENARIO_PACKAGE_IDS` 增加 `2: "aoharu"` | `tools/update-uma-database.py` |

`AoharuPolicy.cpp` 的日程表和 `scenario.json` 的 `unityCup.rounds` 必须一致，`ScenarioPatchTests`「Unity Cup keeps character goals…」会逐项比对。

## 骨架（2026-12-27）

已完成：

- `resource/hachimi/aoharu/`：`manifest.json`（`builtin:aoharu`）、`scenario.json`、`events/events.json`（`aoharu_tutorial`、`aoharu_team_name`、`aoharu_zenith_declares_war`、`aoharu_unity_cup_finals_after`；`aoharu_tutorial` 已有 `ocrTitle`，其余只有标题和备注）。
- `AoharuScenarioModule`：
  - 主界面优先读 `scenario.value.turns_to_team_race`，读不到按日程推算距下一轮的回合数。
  - 读 `scenario.text.team_rank`，读不出来保留上一次的值。
  - 在 `aoharu_team_race_result` 上按 `team_won` / `team_lost` 记每轮胜负，同一轮只记一次。
  - 每次进团队赛最多做 12 个决定，回到主界面后清零。
- `ChooseOpponent`：选最上面（最强）且有把握项目 ≥ 3 的队；都不够就选有把握项目最多的，平手选弱的；完全读不到选最下面的。
- `UnityTrainingBonus`：Unity 队员 2 分、可 Burst 8 分、可 Extreme Burst 12 分，经典年结束前乘 1.25，第 72 回合后为 0。权重是本项目定的，还没接进评分器。
- 测试：`tests/Career/AoharuScenarioTests.cpp`（`[Aoharu]`）和 `ScenarioPatchTests` 中的 Unity Cup 用例。

### 预留的画面 id 与动作

模块已经会回答下面这些画面，但它们还没有识别资源，现在不会出现。截图之后在 `screens/` 写识别、在 `execution.json` 写同名任务：

| 画面 id | 模块读取 | 动作 |
| --- | --- | --- |
| `aoharu_team_race_day` | — | `team_race.open` |
| `aoharu_opponent_select` | `scenario.value.opponent_{1,2,3}_favorable`（有把握的项目数） | `team_race.opponent_{1,2,3}` |
| `aoharu_team_race_confirm` | — | `team_race.start` |
| `aoharu_team_race_playback` | — | `team_race.skip` |
| `aoharu_team_race_result` | `scenario.flag.team_won` / `team_lost` | `team_race.next` |
| `aoharu_team_name` | — | `team_name.confirm`（保留推荐队名） |

## 待补实机截图

截图放 `testdata/hachimi/aoharu/captures/`，900×1600：

1. **Career Main**：底部按钮排布（是否能用 `four_button_command_row`）、团队赛倒计时位置、Team Rank 显示位置，以及 Team 按钮。
2. **训练预览**：Unity Training 图标、白色火焰、紫色 Extreme 图标的样子和位置，决定 `AoharuTrainingExtension` 怎么做。设施等级显示是否随 Team Rank 变化。
3. ~~**Tutorial 与剧本事件**~~（已于 2026-12-29 实机核对并接入）。
4. **队名选择**（出道年 9 月后半）。
5. **团队赛整套**：入口、3 支对手卡（Tazuna 的胜率标记长什么样）、编队页、确认、比赛播放 / 只看结果、每场结果、本轮汇总、随机加人提示。
6. **Unity Cup 决赛**与之后进入 URA Finale 的过渡。
7. **Complete Career**：是否和 URA 一样。

## 后续代码项

1. 截图后写 `screens/` 与 `execution.json`，把预留画面接上。
2. 写 `AoharuTrainingExtension`，读 Unity / Burst 图标，用 `UnityTrainingBonus` 加分，接进 `UraTrainingFlowAdapter`。
3. 编队页：现在默认用自动编队（GameTora 提到左下角能关闭自动编队提示），以后再考虑手动调整。
4. 运行 `tools/update-uma-database.py --stages events`，把 `scenario_id: 2` 的事件 `package` 更新为 `"aoharu"`。
