<div align="center">

# 🎲 RouletteBM

![Version](https://img.shields.io/badge/version-0.1.0-d7141e?style=for-the-badge&labelColor=111113)
![Game](https://img.shields.io/badge/Hitman-Blood%20Money-d7141e?style=for-the-badge&labelColor=111113)
![Requiem](https://img.shields.io/badge/Requiem%20mod-SDK%203-f2f2f2?style=for-the-badge&labelColor=111113)

**Random contracts for Hitman: Blood Money, as in the later games.**

</div>

## What it does

- 🎰 **A real roulette**: a **Roulette** button in the game's main menu opens the contract sheet; pick a mode (Assassin, Purist, Freestyle), watch the draw roll live, then accept, reroll or refuse.
- 🎯 **A contract drawn at random**: one to three people of the mission, its own targets among the others with no preference, each one named; the way he must die (fiber wire, Silverballer, any pistol, shotgun, sniper rifle, poison, an accident…) and the clothes 47 must wear then.
- ⚠️ **Complications** if you want them: Silent Assassin, only the targets, no bodies found, never spotted, no witnesses.
- 📋 **Drawn before the briefing**: the sheet tells the weapons to bring, scores the difficulty and gives a code to share the contract.
- 👁️ **Followed live**: top right of the screen, each target ticked off as he dies, or crossed out with how he really died; Instinct shows the contract's targets in red, not the mission's.
- 🌍 Names and clothes in the game's own words and language; the rest in English, French, Spanish, Italian or Russian.
- 💾 Kept until it is refused or drawn again.
- 🪟 The sheet shows over the game when it runs in a window.

## Install

RouletteBM is a [Requiem](https://github.com/Stenda-Group/Requiem) mod: install Requiem (the version after 0.1.5), then put `RouletteBM.dll` in the game's `Requiem\mods` folder and the `ui` folder in `Requiem\mods\RouletteBM`. The sheet needs the Microsoft Edge WebView2 Runtime, already part of Windows 10 and 11.

## Build

Visual Studio 2022 (C++, x86); `tools\get_webview2.ps1` once (the WebView2 SDK), then `tools\build.cmd --install`. The mod only talks to the game through Requiem's SDK, [`sdk/RequiemMod.h`](sdk/RequiemMod.h).

What each mission holds (its people, the clothes they would give 47) is recorded by the mod while the mission is played; `tools/roulette_missions.py` writes those recordings into `src/RouletteMissions.inc`.
