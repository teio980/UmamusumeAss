<p align="center">
  <img src="docs/images/banner.svg" alt="Umamusume Assistant (UmamusumeAss) — Global Auto Career and Daily Bot" width="100%">
</p>

<h1 align="center">Umamusume Assistant (UmamusumeAss)</h1>

<p align="center">
  <a href="https://github.com/teio980/UmamusumeAss/releases/latest"><img src="https://img.shields.io/github/v/release/teio980/UmamusumeAss?style=for-the-badge&color=ee4f9b&label=version" alt="version"></a>
  <img src="https://img.shields.io/badge/Windows-2f6df0?style=for-the-badge" alt="Windows">
  <img src="https://img.shields.io/badge/macOS-Apple%20Silicon-24458f?style=for-the-badge" alt="macOS Apple Silicon">
  <img src="https://img.shields.io/badge/Game-Global%20version-22a66a?style=for-the-badge" alt="Global version of the game">
</p>

<p align="center">
  <b>English</b> · <a href="README.zh-CN.md">简体中文</a> · <a href="https://teio.my/umamusume-assistant/">Website</a>
</p>

**Umamusume Assistant (UmamusumeAss)** is a cross-platform automation assistant and auto-career bot for the **Global version** of *Umamusume: Pretty Derby*, running natively on **Windows** and **macOS (Apple Silicon)** with no Python or manual dependency setup required. Line up the tasks you want, press start, and it launches the game in your Android emulator over ADB, runs your races, collects your rewards and trains a whole Career while you do something else.

<p align="center">
  <img src="docs/images/screenshot.webp" alt="UmamusumeAss running a Career, with the task queue and live log" width="860">
</p>

## What it can do

Pick what you want done, in any order:

<table>
<tr>
<td align="center" width="10%"><img src="src/Umamusume.Avalonia/Assets/GameIcons/GameApp.png" width="52" alt=""></td>
<td width="40%"><b>Start game</b><br>Opens the game and waits until it is ready.</td>
<td align="center" width="10%"><img src="src/Umamusume.Avalonia/Assets/GameIcons/Career.png" width="52" alt=""></td>
<td width="40%"><b>Career training</b><br>Trains from trainee selection to the final results, up to 50 runs in a row.</td>
</tr>
<tr>
<td align="center" width="10%"><img src="src/Umamusume.Avalonia/Assets/GameIcons/TeamTrials.png" width="52" alt=""></td>
<td width="40%"><b>Team race</b><br>Runs 1–5 Team Trials races.</td>
<td align="center" width="10%"><img src="src/Umamusume.Avalonia/Assets/GameIcons/DailyRaces.png" width="52" alt=""></td>
<td width="40%"><b>Daily race</b><br>Earns Monies or Support Points at the difficulty you choose.</td>
</tr>
<tr>
<td align="center" width="10%"><img src="src/Umamusume.Avalonia/Assets/GameIcons/Presents.png" width="52" alt=""></td>
<td width="40%"><b>Collect mail rewards</b><br>Empties your present box.</td>
<td align="center" width="10%"><img src="src/Umamusume.Avalonia/Assets/GameIcons/Missions.png" width="52" alt=""></td>
<td width="40%"><b>Collect mission rewards</b><br>Claims finished Daily, Main, Titles and Special missions.</td>
</tr>
<tr>
<td align="center" width="10%"><img src="src/Umamusume.Avalonia/Assets/GameIcons/Shop.png" width="52" alt=""></td>
<td width="40%"><b>Friends &amp; Shop</b><br>Buys only the shop items you picked.</td>
<td align="center" width="10%"><img src="src/Umamusume.Avalonia/Assets/GameIcons/TpDrink.png" width="52" alt=""></td>
<td width="40%"><b>Restore TP</b><br>Can use Toughness 30 when a Career needs more TP.</td>
</tr>
</table>

## A Career that thinks about every turn

The smart strategy looks at each training before choosing. It weighs the stat gains and failure rate, and also knows when to rest, go to the infirmary or race for a goal.

<p align="center">
  <img src="docs/images/training.svg" alt="Animation: five trainings are compared and the best one is selected" width="100%">
</p>

- **Your build**: choose the trainee, support deck, friend card and legacy, and set how much each stat matters.
- **Your skills**: list the skills you want in order of priority, and it learns them as points allow.
- **Your races**: set a running style, and decide whether alarm clocks are used to retry a loss.
- **Two modes**: play a Career turn by turn (URA Finale, Trackblazer, Grand Concert, Grand Masters, and Unity Cup in development), or set up the game's own Independent Training with a focus, agenda and skills.
- **Picks up where it left off**: an interrupted Career can be resumed.

## How it works

It plays the way you do: by looking at the screen. Everything runs on your own computer, over the standard Android debugging connection (ADB).

<p align="center">
  <img src="docs/images/loop.svg" alt="Animation: see, read, decide, act, repeat" width="100%">
</p>

## Get started

1. Download the latest version from **[Releases](https://github.com/teio980/UmamusumeAss/releases/latest)**.
   - **Windows**: `setup.exe` to install, or the `full.zip` to run without installing.
   - **macOS**: the `.app.zip`, for Apple Silicon Macs.
2. Install the Global version of the game in an Android emulator, such as MuMu, LDPlayer, BlueStacks or Nox, and turn on ADB in the emulator's settings.
3. Open UmamusumeAss, connect to the emulator, add your tasks and press **Start queue**.

The app is available in English and Simplified Chinese, and can update itself from within the app.

## Error screenshots

When a task reports an error, the assistant saves the emulator frame as a local PNG. Search the log for `Error screenshot` to find its full path. The assistant keeps the latest 50 screenshots in `logs/screenshots` under the user data directory. Repeated errors on the same frame produce one file. Canceling a task does not trigger a screenshot.

The desktop app saves a matching `.log` beside each screenshot. It contains up to 300 preceding entries, the screenshot notification and up to 30 subsequent entries. The next screenshot starts a new log. Old screenshots and their logs expire together. The app also writes to `logs/latest.log`, rotating it to `logs/previous.log` at 5 MiB.

When reporting a bug, include the matching `.png` and `.log`. Check the image for account details and notifications before sharing it.

## Please note

UmamusumeAss is an unofficial fan project, not affiliated with or endorsed by Cygames. The game, its characters and its artwork belong to their respective owners. Automation may go against the game's terms of service and could put your account at risk, so use it at your own discretion.
