# Grand Masters 剧本补丁

补丁包：`resource/hachimi/grand_masters/`，当前 `moduleType: builtin:ura`。
通用规则见 [剧本补丁规范](../scenario-patch-spec.md)。

## 与 URA 的区别

| 项目 | URA | Grand Masters |
| --- | --- | --- |
| 最终赛 | 预选 → 半决赛 → 决赛（三场） | Grandmasters 一场，SWBC 后再训练 5 回合 |
| 年末赛 | 无 | 每年 12 月后半强制参加：Growth Race（第 24 回合）、WBC（48）、SWBC（72），输了不会结束育成 |
| 剧本资源 | — | 欠片（红 Darley / 蓝 Godolphin / 黄 Byerley × 6 种属性），8 个集满后须在 Insight Tree 手动吸收叡智 |
| 属性上限 | — | 速 1500 / 耐 1400 / 力 1500 / 根 1300 / 智 1300 |
| 剧本事件 | URA 决赛事件 | 决赛前一回合选择女神（Those Who Ran Before）；结束事件 To the Runners of Tomorrow |

角色目标链与 URA 相同；不吸收叡智也能推进育成，只是集满后不再获得欠片。

## 主界面布局（实机 2026-12-13，900×1600）

主界面和训练页的通用布局部分已移到共享布局 `layouts/four_button_main/`（与 Grand Concert 共用，见
[剧本补丁规范 2.1](../scenario-patch-spec.md#21-共享布局)）。GM 包里只留 GM 专属的：Grandmasters 标题模板、
年末赛倒计时、欠片加成气泡和 Insight Tree 弹窗。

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
| Wisdom Acquired!（欠片满 8 个） | `grand_masters_wisdom_acquired` | `wisdom.confirm` → Confirm，打开 Insight Tree | 不吸收就拿不到新欠片；吸收时机策略（如红色留到年末赛）以后由剧本模块覆盖 |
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
`CareerObservation::scenarioValues["turns_to_year_end_race"]`，留给剧本模块使用。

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
12 月后半那回合本身就是比赛时，年末赛紧接着会成为第三场连续比赛，底包可能在出赛页暂停。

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
- 共享布局 `layouts/four_button_main/`：主界面 OCR 区域、指令栏任务、医务室区域（`catalog.json`）、训练页收益区域、Race Day 画面和它的 Race / Skills 按钮；
  模板在该布局的 `templates/turn/`。GM 的 `screens/turn/` 只留年末赛倒计时、欠片气泡、标题模板和 Insight Tree。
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

## 需要代码的部分

1. **年末赛不属于目标链**：模块要按 `yearEndRaces` 的回合识别年末赛，结果只记录，不推进目标，输了也不失败。
2. **决赛前的 5 个训练回合**：URA 一进入 `finale_underway` 就去比赛，GM 应在目标剩余回合为 0 时才比赛。
3. **比赛结果校验**：剧本比赛需要结果截图（`observedOutcome.capture`）；`career.runtime_frame` 集合根在底包，补丁要新增自己的集合。
4. **剧本模块** `builtin:grand_masters`：Insight Tree、吸收叡智时机、欠片训练评分、女神选择。
