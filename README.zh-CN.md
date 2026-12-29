<p align="center">
  <img src="docs/images/banner-zh.svg" alt="赛马娘国际服自动育成助手 · Umamusume Assistant (UmamusumeAss)" width="100%">
</p>

<h1 align="center">赛马娘国际服自动育成助手 · Umamusume Assistant</h1>

<p align="center">
  <a href="https://github.com/teio980/UmamusumeAss/releases/latest"><img src="https://img.shields.io/github/v/release/teio980/UmamusumeAss?style=for-the-badge&color=ee4f9b&label=%E7%89%88%E6%9C%AC" alt="版本"></a>
  <img src="https://img.shields.io/badge/Windows-2f6df0?style=for-the-badge" alt="Windows">
  <img src="https://img.shields.io/badge/macOS-Apple%20Silicon-24458f?style=for-the-badge" alt="macOS Apple Silicon">
  <img src="https://img.shields.io/badge/%E6%B8%B8%E6%88%8F-%E5%9B%BD%E9%99%85%E6%9C%8D-22a66a?style=for-the-badge" alt="游戏国际服">
</p>

<p align="center">
  <a href="README.md">English</a> · <b>简体中文</b> · <a href="https://teio.my/umamusume-assistant/zh/">官方网站</a>
</p>

**Umamusume Assistant（UmamusumeAss）** 是一款专为《赛马娘 Pretty Derby》**国际服**打造的跨平台自动育成与日常助手，也就是常说的赛马娘脚本，原生支持 **Windows** 与 **macOS（Apple Silicon）**，无需配置 Python 环境，下载即可使用。把想做的事排进队列，点一下开始，它就会通过 ADB 在安卓模拟器里启动游戏、跑比赛、领奖励，甚至从头到尾养完一匹马娘，你可以去忙别的。

<p align="center">
  <img src="docs/images/screenshot.webp" alt="UmamusumeAss 正在育成，左侧是任务队列，右侧是实时日志" width="860">
</p>

## 能做什么

想做什么就选什么，顺序随你排：

<table>
<tr>
<td align="center" width="10%"><img src="src/Umamusume.Avalonia/Assets/GameIcons/GameApp.png" width="52" alt=""></td>
<td width="40%"><b>启动游戏</b><br>打开游戏，并等到可以操作为止。</td>
<td align="center" width="10%"><img src="src/Umamusume.Avalonia/Assets/GameIcons/Career.png" width="52" alt=""></td>
<td width="40%"><b>育成</b><br>从选马娘一路养到结算，最多连续 50 轮。</td>
</tr>
<tr>
<td align="center" width="10%"><img src="src/Umamusume.Avalonia/Assets/GameIcons/TeamTrials.png" width="52" alt=""></td>
<td width="40%"><b>团队竞技场</b><br>自动跑 1–5 场。</td>
<td align="center" width="10%"><img src="src/Umamusume.Avalonia/Assets/GameIcons/DailyRaces.png" width="52" alt=""></td>
<td width="40%"><b>日常赛</b><br>按你选的难度，刷 Monies 或 Support Points。</td>
</tr>
<tr>
<td align="center" width="10%"><img src="src/Umamusume.Avalonia/Assets/GameIcons/Presents.png" width="52" alt=""></td>
<td width="40%"><b>领取邮箱奖励</b><br>把礼物箱清空。</td>
<td align="center" width="10%"><img src="src/Umamusume.Avalonia/Assets/GameIcons/Missions.png" width="52" alt=""></td>
<td width="40%"><b>领取任务奖励</b><br>领取每日、主线、称号和特别任务中已完成的奖励。</td>
</tr>
<tr>
<td align="center" width="10%"><img src="src/Umamusume.Avalonia/Assets/GameIcons/Shop.png" width="52" alt=""></td>
<td width="40%"><b>好友与商店</b><br>只买你勾选的商品。</td>
<td align="center" width="10%"><img src="src/Umamusume.Avalonia/Assets/GameIcons/TpDrink.png" width="52" alt=""></td>
<td width="40%"><b>补充 TP</b><br>育成 TP 不足时，可以自动使用 Toughness 30。</td>
</tr>
</table>

## 每个回合都会思考的育成

智能策略会先把各项训练看一遍，综合属性收益和失败率再做选择；该休息、该去保健室、该为目标出赛的时候，它也会自己判断。

<p align="center">
  <img src="docs/images/training-zh.svg" alt="动画：比较五项训练，选出最好的一项" width="100%">
</p>

- **阵容你定**：马娘、支援卡组、好友支援卡和继承都能选，五项属性各占多少权重也由你决定。
- **技能你定**：按优先级列出想要的技能，点数够了就依次学习。
- **比赛你定**：选择跑法，并决定输了要不要用闹钟重赛。
- **两种模式**：逐回合完成育成（支持 URA Finale、Trackblazer、Grand Concert、Grand Masters，Unity Cup 开发中），或者配置好侧重、赛程和技能，交给游戏自带的 Independent Training。
- **中断可续**：育成被打断后，可以接着继续。

## 它是怎么运作的

和你一样，靠“看屏幕”来玩。所有操作都在你自己的电脑上进行，通过标准的安卓调试连接（ADB）控制模拟器。

<p align="center">
  <img src="docs/images/loop-zh.svg" alt="动画：看、认、想、做，循环往复" width="100%">
</p>

## 开始使用

1. 在 **[Releases](https://github.com/teio980/UmamusumeAss/releases/latest)** 下载最新版本。
   - **Windows**：`setup.exe` 是安装版，`full.zip` 解压即用。
   - **macOS**：下载 `.app.zip`，适用于 Apple 芯片的 Mac。
2. 在安卓模拟器（如 MuMu、雷电、BlueStacks、夜神）里安装游戏国际服，并在模拟器设置中开启 ADB。
3. 打开 UmamusumeAss，连接模拟器，添加任务，然后点击**开始队列**。

界面支持简体中文和英文，有新版本时可以在应用内更新。

## 报错截图

任务报错时，助手会将模拟器画面保存为本地 PNG。在日志中搜索 `Error screenshot` 可找到完整路径。截图保存在用户数据目录的 `logs/screenshots` 下，自动保留最近 50 张。同一帧重复报错只保存一次。手动取消不会触发截图。

桌面端在同一目录保存同名 `.log`，包含截图通知前最多 300 条日志、通知本身，以及随后最多 30 条日志。下一张截图会开始新的记录。旧截图和同名日志一起清理。完整运行日志写入 `logs/latest.log`，达到 5 MiB 后轮换为 `logs/previous.log`。

反馈问题时，请附上同名的 `.png` 和 `.log`。分享前请检查画面中的账号信息及通知。

## 使用须知

UmamusumeAss 是非官方的爱好者项目，与 Cygames 没有关联，也未获其认可。游戏、角色及美术素材的版权归各自权利人所有。自动化操作可能违反游戏服务条款，并给账号带来风险，请自行斟酌使用。
