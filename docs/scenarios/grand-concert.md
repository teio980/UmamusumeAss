# Grand Concert 剧本补丁

补丁包：`resource/hachimi/grand_concert/`，当前 `moduleType: builtin:ura`，`status: development`。
通用规则见 [剧本补丁规范](../scenario-patch-spec.md)。日服名 Grand Live（グランドライブ）。

以下规则来自 GameTora、uma.guide、umamusu.wiki（2026-12-14 查阅），**尚未用实机截图核对**。

## 与 URA 的区别

| 项目 | URA | Grand Concert |
| --- | --- | --- |
| 最终 | 预选 → 半决赛 → 决赛（三场比赛） | 资深 12 月后半的 Grand Concert（Live，不是比赛）；攻略都没提 URA 决赛，按"目标链结束即育成结束"处理，待实机确认 |
| 固定节点 | — | 宣传 Concert：出道 12 月后半（24）、经典 6 月后半（36）、经典 12 月后半（48）、资深 6 月后半（60）；Grand Concert（72） |
| 剧本资源 | — | 5 种 Performance Point：Dance 蓝、Passion 红、Vocal 粉、Visual 黄、Mental 紫（uma.guide 叫 Composure，以游戏内为准） |
| 点数来源 | — | 训练：主类型约 60%、副类型约 30%，其余三种分 10%；友情训练额外给一种（倾向最少的那种） |
| 点数上限 | — | 每种 200，每场成功的 Concert +50 |
| Lesson | — | 第 5 回合事件「グランドライブ再建計画、開始！」后解锁。3 个选项，买 Technique（体力 / 技能点 / 属性 / 技能 Hint）或歌曲；点数不足时确认变"预约" |
| 歌曲 | — | Mastery Bonus 立即生效；Concert Bonus 在下一场 Concert 后生效。3 首歌填满 Hype 槽，满槽大成功 |
| 属性上限 | — | 速 1600 / 耐 1300 / 力 1300 / 根 1500 / 智 1300 |
| 比赛 | — | 额外比赛不给点数 |

| 设施 | 主要 | 次要 |
| --- | --- | --- |
| 速 | Dance | Visual |
| 耐 | Passion | Vocal |
| 力 | Vocal | Mental |
| 根 | Visual | Dance |
| 智 | Mental | Passion |

攻略之间有冲突：大成功的奖励（属性上限 / 全属性 +10 / 属性+技能点+粉丝）、Lesson 刷新条件（任意购买 / 只有 Technique）。

## 主界面和训练页（实机 2026-12-14，900×1600）

截图 `testdata/hachimi/grand_concert/captures/turn/career_main_20261214.png`，训练预览
`captures/smart_runtime_20261214/`。布局与 Grand Masters 相同（外壳是紫色，GM 是红色），直接用共享布局
`layouts/four_button_main/`：回合卡、阶段、目标、Details、第二行四个小按钮（第三个是锁定的 "?"，
推测是 Lesson）、训练收益数字 y 990。

唯一差异：GC 的 Recreation 字比 GM 大约 1.1 倍（多次截图一致，不是动画）。GM 模板在 GC 上只有 0.906，
底包模板 0.929，阈值 0.94。为此让彩色匹配（`MatchTemplateColor` / `MatchTemplateColorText`）也支持
`scaleCandidates`，布局里写 `[1.0, 1.05, 1.1]`：GC 0.978，GM 1.0。

回合卡下方的 "?" 框在教程事件之后变成 "Concert in 19 turn(s)"（剩 7 回合时），位置同 GM 年末赛倒计时；
还没加 `scenario.value.turns_to_concert`，需要一张事件之后的主界面截图。

## Race Day

出道战的 Race Day 和 GM 同一布局：三个按钮 Skills / Race! / Lessons（GM 是 Tree），Race Day 横幅比 URA 左移到 x 356。
`race_day` 画面和 `race_day_race_open_list` / `race_day_skills_open` 已移到共享布局 `layouts/four_button_main/screens/race/`；
GM 只用 `extendOcrRegions` 在上面加年末赛倒计时。截图 `testdata/hachimi/grand_concert/captures/race/race_day_debut_20261215.png`。
比赛之后的结果 / 奖励页还没看到，GM 在那里有自己的覆盖（`reward`、`race_runner_*`），GC 是否需要待实跑确认。

## 剧本事件

Tutorial（第一回合后的 Main Scenario Event）和 GM 一样：左上角是剧本标志，有两个选项，没有 Event Effects 按钮。
`events/events.json` 的 `gc_tutorial` 用 `ocrTitle` 按标题 "Tutorial" 识别，点第二个选项 "No, I think I'm okay."
跳过讲解页。第二个选项的动作 `event.choice_second`（黄色马蹄）在底包 `career/event/`，GM 和 GC 共用。
截图 `testdata/hachimi/grand_concert/captures/event/scenario_event_tutorial_choice_20261214.png`。

没有选项的剧本事件（"The First Concert Ends!"、"New Supporters!"）靠 `scenario_event` 识别：`screens/event/profile.json`
和 GM 一样替换识别模板为剧本标志 `templates/event/scenario_event_logo.png`（"Our Grand Concert"），自动推进。

## Concert

第一场 Concert 在出道年 12 月后半那回合的训练之后出现（日程页写 "After Junior Year Late Dec"）。全流程已实机走过一遍，
截图在 `testdata/hachimi/grand_concert/captures/concert/`。都是 `interrupt` 画面，定义在 `screens/concert/`：

| 画面 | 识别 | 动作 |
| --- | --- | --- |
| Concert 日：左上 "Concert"，Hype Level，Lessons + Concert（Goal）两个按钮；可能带台词气泡 | `grand_concert_concert_day`：Concert 按钮 + Lessons 按钮 | `concert.open` → Concert（**不买 Lesson**） |
| 确认框 "Ready to start the concert?" Cancel / Start | `grand_concert_concert_confirmation`：提示句 + Start | `concert.start` → Start |
| 演出画面，顶部 "Nth Concert" 横幅，右下快进 | `grand_concert_concert_playback`：快进按钮 + "Concert" 字样 | `concert.skip` |
| "SUCCESS" + Next | `grand_concert_concert_result`：SUCCESS + Next；priority 2，排在底包 `goal_objective_complete`（3，同样的绿条和 Next）之前 | `concert_result.next` |
| 剧本事件 "The First Concert Ends!"（属性 +3） | `scenario_event` | 自动推进 |
| Concert 日程页（各场 Held / SUCCESS、Turns left）+ Next | `grand_concert_concert_schedule`："Grand Concert" 行标题 + Next | `concert_schedule.next` |
| 剧本事件 "New Supporters!" | `scenario_event` | 自动推进，之后回到普通回合（New Year's Resolutions 事件） |
| 下一回合开始时盖在主界面上的 "Bonuses Updated!"（"Concert bonuses updated!"）Close / Confirm | `grand_concert_bonuses_updated`：提示句 + Close | `bonuses_updated.close` → Close，回到 Career Main |

未见过：失败的结果页（没有 SUCCESS，目前会卡住）、最后的 Grand Concert（资深 12 月后半）。
Lesson 页也截了（`lessons_20261215.png`：顶部五种点数，三个 Technique 卡片，每张写点数花费；底部 Back / Concert Info），
购买策略属于剧本模块，还没做。

## 已完成（骨架）

- `manifest.json`：引用共享布局 `four_button_main`；登记 `scenario.json`、`objectives.json`、`races.json`、`events/events.json`；
  自己的 `screens` / `execution` 暂为空。
- `scenario.json`：`finalSeries.stages` 置空（`chain_complete` 后直接 `finished`）；登记 5 场 Concert 回合、Lesson 解锁回合、
  点数类型和上限、属性上限（目前只是数据，代码不读）。
- `objectives.json` / `races.json` / `events/events.json`：用 `removes` 去掉 URA 三场决赛及其事件；
  `career_goals_complete` 的下一项改为 `scenario_complete`。角色目标链沿用 URA。
- 测试：`ScenarioPatchTests` "Grand Concert drops the URA finale and ends after the goal chain"、
  "Grand Masters and Grand Concert share the four-button Career Main layout"；
  `CareerRuntimeReplayTests` "Grand Concert main reads the shared four-button layout"（回合数 11、目标、阶段、医务室、五个按钮）；
  `UraTrainingVisualReplayTests` "Grand Concert visual scan reads gains at the shared four-button layout"（五个训练的收益全部读对）；
  `CareerRuntimeReplayTests` "Grand Concert tutorial is recognized by title and skips the explanation"、
  "Four-button scenarios find the moved Race Day banner, Race and Skills buttons"（GM 和 GC 两张截图）；
  "Grand Concert concert runs from its Concert day to the schedule popup"（Concert 全流程、两个剧本事件、Bonuses Updated 弹窗）；
  "Grand Concert main still reads after Lessons replace the scenario button"（Lesson 解锁后主界面：第四个小按钮变成 Lessons，回合数 8、目标、五个按钮）。

## 待补截图

截图放 `testdata/hachimi/grand_concert/captures/`。

1. Lesson 解锁后的主界面（"?" 按钮变成什么）；教程之后的主界面（Concert 倒计时数字）。
2. Lesson 解锁后的训练选择页（点数预览、友情训练）。
3. Lesson 页：点数不够（预约）的状态。
4. Concert 失败的结果页。
5. 资深 11 月前半歌词选择事件；12 月后半 Grand Concert 之后的画面（确认没有 URA 决赛、育成结束流程）。

## 需要代码的部分

1. **空决赛**：`UraScenarioModule` 观察到 `goal_complete` 时无条件进入 `finale_underway` 并标记待比赛；
   `finalSeriesStages` 为空时应直接结束。要看 GC 实际是否出现这个横幅再改。
2. **剧本模块** `builtin:grand_concert`：读点数、Lesson 购买与预约策略、歌曲优先级、按点数给训练加分。
