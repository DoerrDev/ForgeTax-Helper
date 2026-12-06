<p align="center"><img src="icon.svg" width="96" alt="ForgeTax Helper icon"></p>

# ForgeTax Helper — ForgeTax 锻造助手

**English** · [中文](#中文说明)

> A standalone Windows trainer / cheat tool for the Steam game **ForgeTax** (Steam build `27180956`): edit gold, refill Oracle Orb charges, predict the next hammer strike, and reduce ruin/damage odds. Bilingual UI (English by default, 中文 one click away).

**Keywords:** ForgeTax trainer, ForgeTax cheat, ForgeTax gold hack, ForgeTax infinite gold, ForgeTax crystal ball, ForgeTax oracle, ForgeTax prediction, ForgeTax mod, ForgeTax 修改器, ForgeTax 金币修改, ForgeTax 锻造助手, ForgeTax 水晶球, Windows x64, Win32, GDI+, AOB scan, Unity IL2CPP.

## Preview

| English (default) | 中文 |
| --- | --- |
| ![ForgeTax Helper English UI](docs/screenshot-en.png) | ![ForgeTax Helper 中文界面](docs/screenshot-zh.png) |

## Features

| Feature | Description |
| --- | --- |
| Gold | Shows current gold; **Add gold** increases it by the amount you type (1 – 999,999,999, balance capped at 999,999,999). |
| Orb charge | Shows the Lost Crystal Ball charge; **Refill** sets it to 7. |
| Predict strike | Writes the game's own prophecy record for the sword on the anvil, no crystal ball purchase needed. Shows outcome (Ruin / Damage / Hold / Success / Great success), sword number and strike number. |
| Auto-predict | Optional toggle (off by default): predicts again after every hammer strike. |
| Reduce ruin & damage | Optional 25 / 50 / 75 / 100 % cut applied to newly generated prophecies; the removed probability moves to **Hold**. The game still validates the odds on strike. |
| Language | `EN | 中文` switch in the top-right corner. Defaults to English. |
| Safety | Read first, write only on your click. Every action re-detects the process and module, locates data by AOB signature, verifies the field, and reads the value back. A missing, ambiguous or mismatched signature stops the write and shows the reason. |

## Quick start

1. Launch **ForgeTax** from Steam and load a run.
2. Download `Trainer.exe` from the [latest release](../../releases/latest) (or build it, see below) and double-click it. The window reads the current gold.
3. Type an amount, press **Enter** or click **Add gold**. The status bar shows before → after values read back from the game.
4. Put an intact, not-yet-maxed sword on the anvil and click **Predict strike**.

Keyboard: `Tab` / `Shift+Tab` to move focus, `Enter` in the amount box to submit. Per-monitor DPI aware.

## Command line

```text
Trainer.exe [--lang zh|en] --read
Trainer.exe [--lang zh|en] --add 1000
Trainer.exe [--lang zh|en] --set 1000
Trainer.exe [--lang zh|en] --charges 7        (1 – 7)
Trainer.exe [--lang zh|en] --predict [percent] (0 – 100, ruin/damage reduction)
```

The CLI shares the same process detection, AOB lookup, write and read-back code as the GUI. Output is English unless `--lang zh` is given.

## Requirements

- Windows 10 / 11 x64
- ForgeTax on Steam, build `27180956` (other builds are rejected with an explanation)
- ForgeTax and the trainer must run at the same privilege level
- Use in single-player only, at your own risk; back up your save first

## Build from source

Install Visual Studio 2022 C++ Build Tools, then run:

```bat
build.cmd
```

This builds `build\ForgeOracle.dll` (embedded as a resource) and a self-contained `Trainer.exe` (C++17, `/MT`, no runtime to install).

| File | Purpose |
| --- | --- |
| `window.cpp` | Win32 + GDI+ window, CLI entry point |
| `trainer.cpp` | process/module detection, AOB scan, read/write logic |
| `oracle-helper.cpp`, `oracle-request.h` | in-game prophecy helper DLL |
| `i18n.cpp`, `i18n.h` | English / Chinese string table |
| `build.cmd` | MSVC build script |

## FAQ

**Does it work after a game update?** Not until it is re-verified; the build check will refuse to write instead of corrupting memory.

**Where is the language saved?** It is not persisted; the window starts in English every time.

**Windows SmartScreen / antivirus warning?** Unsigned memory-editing tools are commonly flagged. Review the source and build it yourself if in doubt.

---

## 中文说明

**关键词：** ForgeTax 修改器、ForgeTax 锻造助手、ForgeTax 金币修改、ForgeTax 水晶球、ForgeTax 预言、Steam 构建 27180956、Windows x64。

适用于 Windows x64 上 Steam ForgeTax 构建 `27180956` 的独立修改器。界面支持中英文，默认英文，右上角 `EN | 中文` 一键切换。

### 功能

- **金币**：显示当前金币，输入金额点击「加金币」或按 Enter 增加（单次 1 至 999,999,999，余额上限 999,999,999）。
- **水晶球充能**：显示当前充能，「补满」设为 7。
- **预言下一锤**：为砧上的剑写入游戏自己的预言记录，无需购买水晶球，显示结果、剑号和锤数。
- **自动预言**：默认关闭，开启后每次敲击后自动预言下一锤。
- **降低毁坏与损伤**：可选 25% / 50% / 75% / 100%，作用于新生成的预言，减少的概率转到「维持」，落锤时游戏仍会校验概率。
- **安全机制**：启动先读取，点击才写入；每次重新识别进程与模块，用特征码（AOB）定位并校验字段，写入后回读确认。特征码无匹配、不唯一或校验失败时停止写入并显示原因。

### 使用

1. 通过 Steam 启动 ForgeTax 并进入存档。
2. 从 [Releases](../../releases/latest) 下载 `Trainer.exe` 并双击运行，窗口读取当前金币。
3. 输入金额，按 Enter 或点击「加金币」，状态栏显示游戏回读的前后数值。
4. 把完好且未满级的剑放上砧，点击「预言下一锤」。

命令行：`Trainer.exe --read`、`--add 1000`、`--set 1000`、`--charges 7`、`--predict 50`；加 `--lang zh` 可输出中文，如 `Trainer.exe --lang zh --read`。

### 构建

安装 Visual Studio 2022 C++ 构建工具后运行 `build.cmd`，生成内含预言组件的独立 `Trainer.exe`。

### 声明

仅限单机使用，风险自负，使用前请备份存档。游戏更新后需重新验证特征码。
