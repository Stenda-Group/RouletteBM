<div align="center">

# 🎲 RouletteBM

![Version](https://img.shields.io/badge/version-0.1.0-d7141e?style=for-the-badge&labelColor=111113)
![Game](https://img.shields.io/badge/Hitman-Blood%20Money-d7141e?style=for-the-badge&labelColor=111113)
![Requiem](https://img.shields.io/badge/Requiem%20mod-SDK%203-f2f2f2?style=for-the-badge&labelColor=111113)

**Random contracts for Hitman: Blood Money, as in the later games.**

</div>

## What it does

- 🎯 **A contract drawn at random** for one mission or any: one to three people of the mission, its own targets among the others with no preference, each one named; the way he must die (fiber wire, Silverballer, any pistol, shotgun, sniper rifle, poison, an accident…) and the clothes 47 must wear then.
- ⚠️ **Complications** if you want them: Silent Assassin, only the targets, no bodies found, never spotted, no witnesses.
- 📋 **Drawn before the briefing**, from its tab of the F9 menu, which tells the weapons to bring.
- 👁️ **Followed live**: top right of the screen, each target ticked off as he dies, or crossed out with how he really died; Instinct shows the contract's targets in red, not the mission's.
- 🌍 Names and clothes in the game's own words and language; the rest in English, French, Spanish, Italian or Russian.
- 💾 Kept until it is cleared or drawn again.

## Install

RouletteBM is a [Requiem](https://github.com/Stenda-Group/Requiem) mod: install Requiem (0.1.5 or later), then put `RouletteBM.dll` in the game's `Requiem\mods` folder.

## Build

Visual Studio 2022 (C++, x86), then `tools\build.cmd --install`. The mod only talks to the game through Requiem's SDK, [`sdk/RequiemMod.h`](sdk/RequiemMod.h).

What each mission holds (its people, the clothes they would give 47) is recorded by the mod while the mission is played; `tools/roulette_missions.py` writes those recordings into `src/RouletteMissions.inc`.
