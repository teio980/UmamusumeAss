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
| Concert 日：左上 "Concert"，Hype Level，Lessons + Concert（Goal）两个按钮；可能带台词气泡 | `grand_concert_concert_day`：Concert 按钮上的舞台图标 + Lessons 按钮。最后一场的按钮文字换成 "Grand Concert" 并带闪光动画，只有舞台图标各场相同，所以识别和点击都用它 | `concert.open` → Concert；Lessons 有 "!" 时先 `concert.lessons` |
| 确认框 "Ready to start the concert?" Cancel / Start | `grand_concert_concert_confirmation`：提示句 + Start。Grand Concert 的确认框多一个 "Skip the Grand Concert cutscene" 勾选框，提示句下移 30 px（识别区域已放宽）；`scenario.flag.skip_cutscene_unchecked` 读灰色对勾 | 未勾选 → `concert.skip_cutscene_start`（先勾选再点 Start，一个动作）；否则 `concert.start` |
| 演出画面，顶部 "Nth Concert" 横幅，右下快进 | `grand_concert_concert_playback`：快进按钮 + "Concert" 字样 | `concert.skip` |
| 评级（SUCCESS / GREAT SUCCESS）+ Next | `grand_concert_concert_result`：标题右边的麦克风（SUCCESS 与 GREAT SUCCESS 各一张模板，位置和颜色不同）+ Next。面板里的音符会飘动，不能当模板；绿条与底包 `goal_objective_complete` 相同，也不能用；priority 2。Start 之后可直接到这里，漏看演出画面不会卡住 | `concert_result.next` |
| 剧本事件 "The First Concert Ends!"（属性 +3） | `scenario_event` | 自动推进 |
| Concert 日程页（各场 Held / SUCCESS、Turns left）+ Next | `grand_concert_concert_schedule`："Grand Concert" 行标题 + Next | `concert_schedule.next` |
| 剧本事件 "New Supporters!" | `scenario_event` | 自动推进，之后回到普通回合（New Year's Resolutions 事件） |
| 下一回合开始时盖在主界面上的 "Bonuses Updated!"（"Concert bonuses updated!"）Close / Confirm | `grand_concert_bonuses_updated`：提示句 + Close | `bonuses_updated.close` → Close，回到 Career Main |

Grand Concert（资深 12 月后半）实机流程：确认框勾选跳过动画 → Start → "ON STAGE!" 围圈画面（`grand_concert_on_stage`，点中间按钮；左下有 Back）→ 结果页（同普通 Concert）→ 没有 "Main Scenario Event" 横幅的全屏结局剧情（`grand_concert_story_event`：只靠底部 Skip + Log 识别，priority 20 排在所有具体画面之后，只在结果页 / 日程页之后参与识别；flow 为 event，剧情文字变化即算进展，自动播放不点）→ 最终日程页 → Next → 一段无文字的舞台画面（同样算 story）→ 主界面上的 "Bonuses Updated!" → 进入 URA Finale。

未见过：失败的结果页（若标题旁也是同样的麦克风应能识别，未验证）。

## Lessons

剧本模块 `builtin:grand_concert`（`src/UmaAssistantCore/CareerDomain/Scenarios/GrandConcert/`）只在需要时打开 Lessons，
按策略逐张学习，直到没有值得学的再 Back。训练流程沿用 URA。

**何时打开**（不进商店，只看主界面颜色，不做 OCR）：每回合最多一次（Concert 日开演前也算一次机会），并且同时满足

- Lessons 按钮右上角有红色 "!"（`scenario.flag.lessons_badge`）：有可学的卡；没有就不进。
- 点数栏没有粉色 "N more" 标签（`scenario.flag.points_short`）：有标签说明预约的歌还差点数，正在攒，不进。
  点数够了游戏会弹出 "Schedule Notification"，点 To Lessons 直接进商店学。

所以大多数回合不会打开商店。未实机验证：没有可学的卡时 "!" 一定不显示（目前见过的有 "!" 的画面都确实有 Learnable 卡）。
画面在 `screens/lesson/`，截图在 `testdata/hachimi/grand_concert/captures/lesson/`。

| 画面 | 识别 | 动作 |
| --- | --- | --- |
| Career Main 第四个小按钮 "Lessons"（第 5 回合前是 "?"） | `scenario.flag.lessons_button`（按钮上有白字 "Lessons"）才打开 | `action.lessons` |
| Concert 日的 Lessons 大按钮 | — | `concert.lessons` |
| Lessons 商店：左上 "Lessons"、"Performance Points"，三张卡片 | `grand_concert_lessons`；每张卡读标题、Song/Technique、效果、"Learnable!" 标签 | `lessons.card_1..3`（点卡片区域）、`lessons.back` |
| Confirmation（效果预览、Points Left Over、"won't be able to learn the other 2 options"）Cancel / Learn | `grand_concert_lesson_confirmation` | 标题与所选卡一致 → `lesson.learn`；否则 `lesson.cancel` |
| Schedule（点数不够）"Schedule this song?" Cancel / Schedule | `grand_concert_lesson_schedule`；读提示句 | 策略要预约 → `lesson.schedule`；否则 `lesson.cancel` 并本次不再选这张卡 |
| 点已预约的卡："Remove this song from your schedule?" Cancel / Cancel Scheduling（标题同样是 Schedule） | 同上，提示句含 "Remove" | 一律 `lesson.cancel`，保留预约 |
| "Scheduling Complete" / "Schedule Canceled" + Close | `grand_concert_lesson_notice` | `lesson_notice.close` |
| 学一首歌会丢掉已预约的歌时，Learn 后弹出 "Confirm"（"Your trainee won't be able to learn the scheduled song."）Cancel / OK | `grand_concert_lesson_drop_scheduled` | 策略选中的是要学的歌（同档次或差 20 分以内）→ `lesson_drop_scheduled.ok`；否则 `lesson_drop_scheduled.cancel` 并跳过该卡。确认页上如果本次没有选中的卡（中途接管，或刚在这里 Cancel），一律 `lesson.cancel` 回商店重新决策，避免 Learn ↔ Cancel 死循环 |
| 预约的歌点数够了：任意回合行动后盖在主界面上的 "Schedule Notification"（"The song you scheduled can now be learned."）Close / To Lessons | `grand_concert_schedule_notification`（interrupt） | `schedule_notification.to_lessons` → 直接进商店学这首歌 |

实机规则（2026-12-15 验证）：

- 一次显示三张卡；**学其中一张，另两张作废**，换三张新的。Learn 后短暂 "Connecting"，直接回到商店，没有结果页。
- 买得起的卡右上角有黄色 "Learnable!"；买不起的卡点数格变灰。模块用这个标签判断买得起，
  不比较点数：OCR 会漏掉花费格里单独的 "0"。
- 这些描边特殊字体 Tesseract（Windows）读不出来，所以不靠文字 OCR："Learnable!" 和 "Lessons" 按钮按颜色占比判断
  （`scenario.flag.lesson_card_N_learnable`、`scenario.flag.lessons_button`）；点数栏拆成 5 个只框紫色数字的
  `scenario.value.lesson_point_1..5`，按紫色二值化后交给数字 OCR，避开属性图标。粉色 "Scheduled" 标签同样按颜色判断
  （`scenario.flag.lesson_card_N_scheduled`），只取标签超出封面图的下半条，避免封面里的粉色误判。
- 买不起的卡点开是 Schedule（预约）；已预约的卡封面上有粉色 "Scheduled"，点开是取消预约。
  预约后主界面 Lessons 按钮上方显示 "Scheduled"，点数栏缺的那一项显示 "N more"，Lessons 按钮的 "!" 仍可能亮
  （别的卡买得起）。"Schedule" 按钮模板只在按钮正中的小范围里找，避免匹配到 "Cancel Scheduling"。

策略（`GrandConcertLessonPolicy`，来源 uma.guide / GameTora 2026-07 的歌曲评级和建议）：

1. 歌优先。本场 Concert 前已学不足 3 首时任何歌都要（3 首填满 Hype → Great Success）；第 4 首只要 Good 以上；
   4 首以后只要 High。想要的歌里取最好的：买得起就学；买不起但有买得起、评分只差 20 以内的也学；否则**预约**它（已预约就不动），
   不学别的，攒点数。
2. 没有想要的歌时学最好的 Technique（Technique 推进下一首歌出现，每个在 Concert 时还给 5 Skill Pts）：
   体力 ≤55 时 Energy 最优先，属性 / Skill Pts 按数值，Skill Hint 最低；体力接近满时 Energy 最低。
3. 都不满足就 Back（弱歌留到 Concert 之后，社区称 song saving）。
4. 每次访问最多 8 个决定，防止误读循环。Concert 结果页出现后，本场歌数清零。


**培育结束（Complete Career 页）**：GC 的这一页有三个按钮（左 Skills、中 Complete Career、右 Lessons），位置与 URA 不同，
GC 补丁覆盖了 `complete_career_entry_open` / `complete_career_entry_skills_open` 并读自己的 Skill Pts 位置
（框住整个白色 "Skill Pts N" 标签：只框数字会切到 "Pts" 和按钮边缘，Tesseract 什么都读不出来）。
Lessons 有 "!" 时先进商店全部花光（同 Concert 日规则），回到这一页后由底包技能流程买完配置里还没买的技能，最后点 Complete Career。
**Concert 日开演前全部花光**：看到 Concert 日后到这场 Concert 结果页之前进商店（`LessonContext::spendAll`），不再攒点数、不预约：
有买得起的歌就学（任何档次，按档次取最好的；会丢掉已预约的歌也点 OK），没有歌再学最好的 Technique，直到三张都买不起才 Back。
这次访问最多 40 次决策（平时 8 次）。结果页之后恢复平时规则。

歌曲评级：High = Believe in Miracles!、Run for Our Dream!、Our Blue Bird Days、Grow Up and Shine!、Precious Treasure Box、
Fanfare for the Future!；Great = Run n' Run!、Full Speed Ahead! Umadol Power☆、Here Comes Our Time、Seven Colors Scenery、
Sunbeam Cheer、PRESENT MARCH♪、Dream Sky、The World's at Our Whim、Sky-Blue Spring；Good = Zero Is Where the Center Stands!、
Go This Way；Low = Ring Ring Diary、Getaway! Fallin' Love、Hey, Guess What!、Hoppity Sunny Days♪。未知标题按 Good 以下处理。

框架改动：`scenario.flag.<name>` 颜色区域（`colorMin` / `colorMax` / `minRatio`，像素占比达标即为真）写入
`CareerObservation::scenarioFlags`；`scenario.text.<name>` OCR 区域（读文字，按行排序）写入 `CareerObservation::scenarioTexts`；
`scenario.*` 区域在过渡观察里也读取；剧本动作（`MakeScenarioAction`）从普通画面出发、没有 URA 约定时，
按回合去向观察（剧本弹窗随之加入候选）。

## 已完成（骨架）

- `manifest.json`：引用共享布局 `four_button_main`；登记 `scenario.json`、`objectives.json`、`races.json`、`events/events.json`；
  `moduleType` 为 `builtin:grand_concert`。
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
  "Grand Concert main still reads after Lessons replace the scenario button"（Lesson 解锁后主界面：第四个小按钮变成 Lessons，回合数 8、目标、五个按钮）；
  "Grand Concert Lessons screens are recognized and the shop is read"（商店读取、Learnable、各对话框、每个动作的过渡）；
  `GrandConcertLessonTests`（策略、预约、只在有 "!" 且没有 "N more" 时打开、歌数计数、内置注册）。

## 待补截图

截图放 `testdata/hachimi/grand_concert/captures/`。

1. Lesson 解锁后的主界面（"?" 按钮变成什么）；教程之后的主界面（Concert 倒计时数字）。
2. Lesson 解锁后的训练选择页（点数预览、友情训练）。
3. Concert 失败的结果页。
4. 资深 11 月前半歌词选择事件；12 月后半 Grand Concert 之后的画面（确认没有 URA 决赛、育成结束流程）。

## 需要代码的部分

1. **空决赛**：`UraScenarioModule` 观察到 `goal_complete` 时无条件进入 `finale_underway` 并标记待比赛；
   `finalSeriesStages` 为空时应直接结束。要看 GC 实际是否出现这个横幅再改。
2. **按点数给训练加分**：缺某种点数时偏向能产出它的训练（Speed=Dance/Visual、Stamina=Passion/Vocal、
   Power=Vocal/Composure、Guts=Visual/Dance、Wit=Composure/Passion）。主界面左侧已显示五种点数，可加 `scenario.text` 区域读取。
