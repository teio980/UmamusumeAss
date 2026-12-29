# Grand Masters 剧本补丁

补丁包：`resource/hachimi/grand_masters/`，`moduleType: builtin:grand_masters`（已转正，无 `status: development`）。
通用规则见 [剧本补丁规范](../scenario-patch-spec.md)。国际服全名 Grandmasters: Legacies Immortal（2026-12-01 上线，第五个剧本），GameTora 剧本 id 为 5。

## 与 URA 的区别

| 项目 | URA | Grand Masters |
| --- | --- | --- |
| 最终赛 | 预选 → 半决赛 → 决赛（三场） | Grandmasters 一场，SWBC 后再训练 5 回合 |
| 年末赛 | 无 | 每年 12 月后半强制参加：Growth Race（第 24 回合）、WBC（48）、SWBC（72），输了不会结束育成 |
| 剧本资源 | — | 欠片（红 Darley / 蓝 Godolphin / 黄 Byerley × 6 种属性），8 个集满后须在 Insight Tree 手动吸收叡智 |
| 属性上限 | — | 速 1500 / 耐 1400 / 力 1500 / 根 1300 / 智 1300 |
| 剧本事件 | URA 决赛事件 | 决赛前一回合选择女神（Those Who Ran Before）；结束事件 To the Runners of Tomorrow |

角色目标链与 URA 相同；不吸收叡智也能推进育成，只是集满后不再获得欠片。

## 叡智规则

来自 [GameTora](https://gametora.com/umamusume/grand-masters)（2026-12-02 更新）和
[umamusu.wiki](https://umamusu.wiki/Game:Grandmasters:_Legacies_Immortal)（2026-12-09 修订），2026-12-29 查阅。
标「实机」的已用截图核对，其余尚未核对。

| 女神 | 颜色（实机） | Insight Level 1→5 的常驻效果 | 吸收后一回合内的效果 |
| --- | --- | --- | --- |
| Darley Arabian | 红 | 训练 +5/8/11/13/15%，体力消耗 −10/15/18/20/23% | 体力 +50、心情拉满、设施超过 5 级、比赛奖励 +35% |
| Godolphin Barb | 蓝 | 训练 +5/8/11/13/15%，Hint 率与训练后事件率 +20/25/30/33/35 | 所在设施每张支援卡都给 Hint，另加少量属性和技能点 |
| Byerley Turk | 黄 | 训练 +5/8/11/13/15%，支援事件效果 +10/15/20/23/25%，连锁事件率 +20/40/60/80/90 | 所在设施所有支援卡都触发友情训练，不看羁绊和类型 |

- 欠片从第 3 回合开始掉。普通训练 1 个；友情训练（智力除外）和目标比赛必给 2 个；休息、外出、其他比赛随机 2 个。
  已有 7 个时不会给 2 个；满 8 个后不吸收就不再掉，吸收后的下一回合才重新开始收集。
- 每个欠片让对应属性的训练 +1；每个结晶 +2（两个原料同色）或 +3（异色）。吸收后欠片和结晶的加成清空，只留 Insight Level。
- **颜色由第 1 和第 5 个欠片决定**（合成时颜色总是取左边那个）：两者同色就是那位女神；不同色时比较这两色在 8 个欠片里的数量，
  多的胜出，第三种颜色不算，平手随机。截图 `insight_tree_learnable_20261213.png`（黄蓝蓝红蓝蓝红红 → 蓝）符合这条规则。
- 一局大约能升 11–12 级（带 Progenitors and Guides 约 12–14 级），上限每位 5 级。

年末赛和最终赛的奖励：

| 比赛 | 胜（全属性 / 技能点） | 负 | 女神额外奖励要求的等级 |
| --- | --- | --- | --- |
| Growth Race | +10 / +50 | +5 / +40 | 1 |
| WBC | +15 / +60 | +10 / +50 | 2 |
| SWBC | +20 / +70 | +15 / +60 | 3 |
| Grandmasters | +20 / +80 | — | — |

女神额外奖励只在赢了并且该女神等级达标时给：红 = 技能点 20/30/45，蓝 = 1/2/3 个跑法 Hint，黄 = 随机属性 +10 × 1/2/3。
三场年末赛全胜给 In Body and Mind 的 Hint；结局时三位女神都 ≥ 3 级给 Firm Course Menace 的 Hint。

最终赛前一回合的 "Those Who Ran Before"（选项顺序红、蓝、黄，与事件库一致）：所选女神 ≤ 3 级只给普通技能 Hint；
4 级给稀有技能 Hint、全属性 +10、技能点 +40；5 级两个技能都给；三位等级合计 ≥ 12 时稀有技能 Hint 为 Lv3。

攻略之间的冲突：最终赛要吃到红色叡智的比赛加成，GameTora 说在赛前最后一回合吸收，wiki 说必须在比赛日开赛前触发、最后一回合无效。
目前延长阶段不等待，直接吸收。
In Body and Mind 的 Hint，GameTora 说三场年末赛全胜才给，wiki 的写法是赢其中一场就给。

## 剧本模块（2026-12-29）

代码在 `src/UmaAssistantCore/CareerDomain/Scenarios/GrandMasters/`，测试在 `tests/Career/GrandMastersScenarioTests.cpp`（`[GrandMasters]`）。
`GrandMastersPolicy` 是不看画面的规则，数值与 `scenario.json` 的 `yearEndRaces` / `divineWisdom` 必须一致（`ScenarioPatchTests` 会比对）。

| 功能 | 状态 |
| --- | --- |
| 年末赛是强制比赛 | 已接。比赛日和 Race Details 出现后 `MustRaceNow` 为真，之前已连赛两场也不会在出赛页暂停 |
| 年末赛胜负 | 已接。结果页 `scenario.flag.year_end_race_lost`（Try Again 可点 = 输），只记录，不影响目标链 |
| Insight Level | 已接。吸收确认后 +1；神树页用 `scenario.flag.insight_unobtained_<女神>`（"Unobtained" 比 "Lvl N" 更靠左）和 `scenario.value.insight_level_<女神>`（棕色数字）核对，中途接手的育成也从这里得知等级。每次只接受 +1，其他跳变当作误读。只有数字 1 有截图 |
| 叡智颜色 | 已接。`scenario.flag.wisdom_<女神>` 读神树顶部 "Divine Wisdom" 标题栏颜色。蓝色有截图；红、黄的范围取自同一画面的 Crystals 标题栏 |
| 女神选择 | 已接 `IScenarioModule::RecommendEventOption`：最终赛选等级最高的女神，"A Change of Pace with the Goddesses" 选等级最低的。等级未知时用事件库推荐，用户在“事件选项”里的设置始终优先 |
| 吸收时机 | 规则已写，**目前仍是立即吸收**。红色叡智可以最多等 2 回合（等年末赛，或等体力降到 50 以下）；但关掉神树后要能从主界面重新打开才行，见下 |
| 欠片训练加分 | 只有 `FragmentBonus`，权重是本项目定的，没有接进评分器 |

打开吸收时机需要补的资源（模块已经会用这些名字，主界面读到 `wisdom_ready` 之前不会等待）：

| 画面 | 需要 |
| --- | --- |
| `career_main` | `scenario.flag.wisdom_ready`（Tree 按钮上方的粉色 "Wisdom Ready"），动作 `action.insight_tree`（点 Tree） |
| `grand_masters_insight_tree_learnable` | 动作 `tree.close`，任务可直接用 `grand_masters_tree_close` |

欠片颜色已经量过（900×1600，44×48 的格子；命中该色的像素 ≥ 39%，其他色为 0），接训练加分时可直接用：

| 项 | 值 |
| --- | --- |
| 主界面 / 训练页 Fragments 栏 | 中心 x 62、139，y 531、608、684、761；从左到右、从上到下就是获得顺序 |
| 训练按钮左上角的欠片 | 未选中的 y 1285，x 235（耐）、395（力）、555（根）、715（智）；选中的速在 (77, 1224)。五个按钮同时可见，扫描后读一次就够 |
| 颜色范围（RGB） | 红 225,40,60–255,175,185；蓝 40,60,205–175,190,255；黄 220,140,0–255,215,130 |

## 主界面布局（实机 2026-12-13，900×1600）

主界面和训练页的通用布局部分已拆入共享布局 `layouts/shifted_training_gains/`、`layouts/four_button_command_row/` 与 `layouts/four_button_main/`（见 [剧本补丁规范 2.1](../scenario-patch-spec.md#21-共享布局)）。GM 包里只留 GM 专属的：Grandmasters 标题模板、年末赛倒计时、欠片加成气泡和 Insight Tree 弹窗。

截图：`testdata/hachimi/grand_masters/captures/turn/career_main_predebut_20261213.png`。

| 元素 | URA | Grand Masters | 补丁 |
| --- | --- | --- | --- |
| 回合卡 | 数字在上、"turn(s) left" 在下，`[10, 90, 175, 140]` | 数字在左、文字在右，卡片 `[18, 55, 170, 102]`；数字 `[30, 93]`–`[97, 147]` | `extendOcrRegions` 改 `objective.turns_left` |
| 阶段文字 | 回合卡上方 `x 20–230` | 回合卡右侧 `x 214–418, y 60–74` | 改 `scenario.phase` |
| 目标标题 | `x 316–652` | `x 302–637` | 改 `objective.title` |
| Details 按钮 | 底包模板带了目标栏外框 | 原模板只有 0.68 | 新模板只截按钮本身 + 替换 `career_main_goal_details` |
| 回合卡下方 | Debut 徽章 | 年末赛倒计时（开局为 "?"，之后显示如 "21 turn(s) Until GR"） | 暂不读取；Debut 徽章移到左下 y≈980 |
| 指令栏第二行 | Infirmary / Recreation / Races 三个大按钮 | Infirmary / Recreation / **Insight Tree（锁定，"?"）** / Races 四个小按钮 | 见下 |
| Rest / Training / Skills、体力条、心情、属性栏 | — | 位置相同 | 不改 |
| 训练选择页 | 收益数字 y 983–1016 | 收益数字 y 1000–1036；左侧多了 Tree / Fragments / Active Bonuses；部分预览在 Speed 栏上方有 "+1" 欠片加成气泡（y 943–990）；训练按钮左上角有欠片图标 | `extendOcrRegions` 把六个收益区域和 `training.gain_strip` 改到 y 990、高 50（下边要越过数字轮廓，上边切在气泡底部，气泡碰边会被预处理排除） |

| Race Day | Skills / Race! 两个大按钮，"Race Day" 横幅在右 | Skills（小）/ Race! / Tree 三个按钮，横幅和 Race! 左移 189px，Skills 左移 108px；回合卡显示 "GOAL" | 底包三张模板分数不变（0.955 / 0.908 / 0.973），只改位置：整体替换 `race_day`（识别区域变了），execution 替换两个按钮任务，目标读取区域左移 |

指令栏第二行：

| 按钮 | URA 模板在 GM 上的得分 | 处理 |
| --- | --- | --- |
| Infirmary | 0.947（同尺寸），位置 x 140 → 73 | 沿用底包模板，替换任务 ROI 和 `career.infirmary.button` 区域 |
| Recreation | 0.916 < 0.94 | GM 模板（白字透明底，与底包同法制作）+ 替换任务；`scaleCandidates` [1.0, 1.05, 1.1]（GC 的字大约 1.1 倍） |
| Races | 0.77 < 0.78 | GM 模板（避开训练员头像）+ 替换 `races` / `finale_races` 任务 |

外壳颜色（回合卡、目标栏外框、回合数字）不固定，补丁不依赖它：回合数读的是卡片白色内底（数字颜色不影响），
Details 模板只截按钮、不含外框。回放测试把外壳换成蓝、绿、黄三种颜色验证回合数、目标和 Details。

## 剧本弹窗

| 弹窗 | 画面 | 动作 | 说明 |
| --- | --- | --- | --- |
| Wisdom Acquired!（欠片满 8 个） | `grand_masters_wisdom_acquired` | `wisdom.confirm` → Confirm，打开 Insight Tree | 不吸收就拿不到新欠片；是否等待由剧本模块在神树页决定 |
| Insight Tree，叡智 "Learnable!" | `grand_masters_insight_tree_learnable` | `tree.absorb` → 亮着的 Absorb（彩色匹配） | |
| Absorb 确认框 "Absorb Divine Wisdom and activate its bonuses?" | `grand_masters_absorb_confirmation` | `absorb.confirm` → Absorb | 标题是通用的 "Confirmation"，用提示句识别 |
| Insight Tree 右上角 "Connecting" | `grand_masters_connecting` | `connecting.wait`，不点 | priority 最先，避免等服务器时重复点 Absorb；模板只去掉绿色背景 |
| Insight Tree，"Active!"、Absorb 变暗 | `grand_masters_insight_tree` | `tree.close` → Close | 回到 Career Main |

以上都是 `interrupt` 画面，截图在 `testdata/hachimi/grand_masters/captures/turn/`，回放测试覆盖整条链。
网络中断时的 "Connection Error"（Title Screen / Retry）由全局 `GameRecoveryDialogDetector` 处理，不属于剧本补丁。

## GM Underway（SWBC 之后的 5 个训练回合，实机 2026-12-14）

截图 `captures/turn/career_main_gm_underway_20261214.png`。和平时主界面的区别：

| 变化 | 处理 |
|---|---|
| 左上标题 "Career" 变成 "Grandmasters" | `extendTemplates` 给 `career_main` 加 `career_main_header_grandmasters.png`（"Grandma" 部分，底包识别区只有 120px 宽） |
| 回合卡变成白底红字（"5 turn(s) left"），下方写 "FINISHED" | 底包倒计时读取改为通用：识别区大部分是白色时按"白底彩字"反转后再读（同时清掉卡片边缘） |
| 指令按钮左上角可能有碎片徽章（Rest 红色、Recreation 蓝色） | `career_main_action_rest` 改用只含 "Rest" 字样的模板；Training、Recreation 模板本来就只含文字 |
| 右下角变成带锁的 GRAND MASTERS Races | 目标 "Place 1st in Grandmasters" 剩余回合大于 0 时 URA 模块只训练，不会去点 |

未验证：5 回合结束后 Grandmasters 比赛日的画面。

## 年末赛倒计时

回合卡下方显示到下一场年末赛的回合数："13 turn(s) Until GR"、"23 turn(s) Until WBC"；开局为 "?"；
12 月后半为 "GR begins after this turn"。主界面和 Race Day 用 `scenario.value.turns_to_year_end_race` 读取
（通用写法：`scenario.value.<name>` 先把白字提取出来再读文字，命中 `zeroText` 记为 0；否则用数字识别器读
`numericRoi` 里的白色数字，"?" 不记。数字不走文字识别：Tesseract 会把 12 读成 "] 2"），结果在
`CareerObservation::scenarioValues["turns_to_year_end_race"]`，剧本模块优先用它，读不到时按日程推算。

## 年末赛流程（Growth Race 实机，2026-12-13）

截图在 `testdata/hachimi/grand_masters/captures/race/` 和 `event/`。年末赛在 12 月后半那一回合**之后**进行。

| 步骤 | 截图 | 处理 |
| --- | --- | --- |
| 比赛日：大标题 "GROWTH RACE"，Skills + "GR" 按钮，"Race Day" 横幅在 URA 位置（样式与普通 Race Day 不同），无目标栏 | `growth_race_day` | `grand_masters_year_end_race_day`（interrupt）：点横幅下方 127px 的比赛按钮，按钮文字 GR/WBC/SWBC 不影响；`next` → Race Details |
| Race Details（对话框更高，Race 在 y≈1475） | `growth_race_details` | `grand_masters_year_end_race_details`：底包模板换位置；`next` → `race_runner` |
| 出赛页 → View Results | `growth_race_runner` | 底包 `race_runner` |
| 名次（TAP） | `growth_race_placement_1st` | 底包 View Results 等待流程点空白推进 |
| 结果页 "Try Again \| Next"（赢了 Try Again 是灰的，输了可点、带闹钟） | `growth_race_result_1st`、`wbc_result_2nd` | View Results 的"Next 已出现"判断和 `race_runner_result_next` 都放宽到右侧（底包只看中间，会超时）；输了点 Next 直接进粉丝奖励，没有重赛对话框；`grand_masters_year_end_race_result`（`appearsWith: race_result`）点 Next，不走 `race_result` 的目标校验，年末赛不推进角色目标 |
| 粉丝奖励 → Next | `growth_race_reward`、`wbc_reward_2nd`、`growth_race_reward_2nd` | 覆盖底包 `reward`：识别不变，动作改用 `race_runner_last_next`（下方带训练马 Q 版形象的 Next）；底包的 `rewards_rewards_next` 是 Rewards 结算页的普通 Next，位置偏上，在这里会超时 |
| 剧本事件 "After the Growth Race: Victory"（无选项） | `scenario_event_after_growth_race` | 替换 `scenario_event` 的识别为 GRAND MASTERS 标志，沿用底包的自动推进 |
| 年末赛进度弹窗 → Next | `year_end_schedule_after_growth_race` | `grand_masters_year_end_schedule`（interrupt） |

回放测试 "Grand Masters year-end race runs from its Race Day to the schedule popup" 覆盖每一步的识别、按钮和转场。

WBC 结果页与 GR 布局相同（已验证）。未验证：SWBC；WBC/SWBC 的比赛日；
12 月后半那回合本身就是比赛时，年末赛紧接着会成为第三场连续比赛；剧本模块把年末赛当强制比赛，不会因此暂停（单元测试，未实机验证）。

## 剧本事件

GM 的 Main Scenario Event（左上角是 GRAND MASTERS 标志）有选项但没有 Event Effects 按钮，底包的 `event_choice`
（靠 Effects 按钮识别）和 `scenario_event`（URA Finale 标题模板）都认不出来。补丁用底包已有的按标题识别：
在 `events/events.json` 给事件写 `ocrTitle`，指定画面 `event_choice` 和要点的选项；第二个选项的动作
`event.choice_second`（黄色马蹄图标）在底包 `career/event/`，GC 也用。新的剧本事件出现时，补一条事件和截图即可。
运行 `tools/update-uma-database.py --stages events` 后，这里写的选项会作为该事件的推荐选项进入
`resource/uma/database/global/events.json`（`recommended_reason: "authored"`），用户可以在任务设置“事件选项”里改。

| 事件 | 选项 | 原因 |
| --- | --- | --- |
| Tutorial | 第二项 "No, I think I'm set." | 跳过教程讲解页 |

## 已完成

- `scenario.json`：只写差异，最终赛改为 `grandmasters_final` 一场，登记年末赛回合和属性上限。
- `objectives.json` / `races.json` / `events/events.json`：用 `removes` 去掉 URA 决赛，增加 GM 条目；URA 其余条目自动沿用。
- 共享布局：`layouts/shifted_training_gains/`（训练页收益区域）、`layouts/four_button_command_row/`（底部四键指令栏、医务室区域与三键 Race Day）、`layouts/four_button_main/`（上移的主界面顶栏与 Details）。GM 的 `screens/turn/` 只留年末赛倒计时、欠片气泡、标题模板和 Insight Tree。
- 欠片加成气泡：`training.<属性>_bonus`（y 936、高 56）。扫描器检测到粉红边框才读气泡里的 "+N"，加到该属性收益上，
  并记在 `TrainingCandidate::displayedBonusGains`、写进日志（`bonus=+1/0/...`）；没有边框就是 0；有边框但读不出则该项为 unknown。
  底包没有这些区域，URA 不受影响。气泡数值是否已含在主数字里尚未用一次实际训练核对，目前按"另加"处理。
- 收益数字描边比 URA 粗：底包预处理把红色值 ≥150 的像素算作数字，深红描边会把 0 的空心填死（"+20" 读成 26）。
  训练页六个收益区域声明 `"glyphRedMinimum": 190`（不写为 150，URA 不变）。170/180 时仍会误读，190 的余量不大，
  新截图出现误读时先看这个值。
- 气泡有两种：粉红边框白底、橙色实心（如智力 "+7"）。两种都有粉红色边，现有颜色判断都能识别。
- 训练扫描：`testdata/hachimi/grand_masters/captures/smart_runtime_20261213/` 和 `smart_runtime_20261213b/` 两组五张预览截图，`UraTrainingVisualReplayTests` 用真实 OCR 读出全部收益和气泡。
- 测试：`ScenarioPatchTests`（合成结果）和 `CareerRuntimeReplayTests` 里的 Grand Masters 主界面回放（回合数 11、目标、阶段、医务室、五个按钮全部命中）。

## 待补截图后确认

1. 夏季合宿时第二行按钮的位置（URA 夏季医务室会右移，GM 现在只登记了一个位置）。
2. 医务室可用状态、Races 解锁状态下模板是否仍命中（底包模板同尺寸，Races 现在只验证了锁定状态）。
3. Insight Tree 解锁后的按钮与画面；欠片满 8 个时的主界面。
4. 比赛列表 `race_list` 的 `race.day_status`（URA 读回合卡位置 `[15, 135, 160, 65]`，GM 回合卡布局不同）。
5. 延长阶段的回合文字、四场剧本比赛的比赛日和结果页、女神选择事件。

## 后续代码项

1. 截一张带 "Wisdom Ready" 的主界面，补上面两处资源，打开吸收时机。
2. 接训练页的欠片图标，用 `FragmentBonus` 设置 `scenarioScoreBonus`。
3. "Those Who Ran Before" 的截图：如果没有 Effects 按钮，底包 `event_choice` 认不出来；现有的 `ocrTitle` 动作只覆盖两选项的位置，
   三选项要另加。
4. **比赛结果校验**：剧本比赛需要结果截图（`observedOutcome.capture`）；`career.runtime_frame` 集合根在底包，补丁要新增自己的集合。
5. 年末赛输了是否用闹钟重赛（Try Again）：现在一律点 Next。
