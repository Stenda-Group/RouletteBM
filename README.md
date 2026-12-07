<div align="center">

# 🎲 RouletteBM

![Version](https://img.shields.io/badge/version-0.1.0-d7141e?style=for-the-badge&labelColor=111113)
![Game](https://img.shields.io/badge/Hitman-Blood%20Money-d7141e?style=for-the-badge&labelColor=111113)
![Requiem](https://img.shields.io/badge/Requiem%20mod-SDK%205-f2f2f2?style=for-the-badge&labelColor=111113)

**Random contracts for Hitman: Blood Money, as in the later games.**

</div>

## What it does

- 🎰 **A real roulette**: a **Roulette** button in the game's main menu opens the contract sheet; pick a mode (Assassin, Purist, Freestyle), watch the draw roll live, then accept, reroll or refuse. As in Roulette 47, only Freestyle draws other clothes than 47's suit (his suit among them unless turned off in the settings).
- 🎯 **A contract drawn at random**: one to three people of the mission, its own targets among the others with no preference, each one named; the way he must die (fiber wire, Silverballer, any pistol, shotgun, sniper rifle, poison, an accident…) and the clothes 47 must wear then.
- ⚠️ **Complications** if you want them: Silent Assassin, only the targets, no bodies found, never spotted, no witnesses, no one subdued, no change of clothes, the targets in a given order.
- 📸 **Photos from the game itself**: each target's face and each disguise, cut out, the weapons, and a view of each mission, taken in the game and shipped with the mod.
- 📋 **Drawn before the briefing**: the sheet tells the weapons to bring, scores the difficulty and gives a code to share the contract.
- 👁️ **Followed live**: top right of the screen, each target ticked off as he dies, or crossed out with how he really died; Instinct shows the contract's targets in red, not the mission's.
- 🌍 Names and clothes in the game's own words and language; the rest in English, French, Spanish, Italian or Russian.
- 🚀 **Straight into the mission**: accepting starts it at once, without the game's briefing; 47 brings exactly the contract's weapons (the Silverballer with its best silencer and nothing else). Purist is played on Professional, with no saves.
- ❌ **Failed for real**: a target killed the wrong way ends the mission on the game's own failure screen, which says what went wrong.
- 📖 **B** opens the sheet in the contract's mission, instead of the game's briefing page; the game's objectives are the contract's.
- 📜 **History and streak** of the contracts played, and the update offered when a new version is out.
- 💾 Kept until it is refused or drawn again.
- 🪟 The sheet shows over the game, in a window or in fullscreen, and steps aside when the game is minimised.

## Install

RouletteBM is a [Requiem](https://github.com/Stenda-Group/Requiem) mod: install Requiem (the version after 0.1.5, SDK 5), then put `RouletteBM.dll` in the game's `Requiem\mods` folder and the `ui` folder in `Requiem\mods\RouletteBM`. The sheet needs the Microsoft Edge WebView2 Runtime, already part of Windows 10 and 11.

## Build

Visual Studio 2022 (C++, x86); `tools\get_webview2.ps1` once (the WebView2 SDK), then `tools\build.cmd --install`. The mod only talks to the game through Requiem's SDK, [`sdk/RequiemMod.h`](sdk/RequiemMod.h).

What each mission holds (its people, the clothes they would give 47) is recorded by the mod while the mission is played; `tools/roulette_missions.py` writes those recordings into `src/RouletteMissions.inc`.

The photos come from the game through Requiem's camera: **Photograph the mission** in the Roulette tab of the F9 menu takes the faces, suits and weapons of the mission still missing (the game stands still for a few seconds). `tools/collect_photos.py` copies them from the game's folder into `ui/photos`, which ships with the mod; faces and suits are cut out and framed alike on the way (`tools/cutout.py`, keeping the best of several sides when the mission was photographed with `test=10 photos takes` in `settings.ini`: `pip install onnxruntime` and the `u2net_human_seg.onnx` model of the rembg project in `tools/models`). `tools/review_photos.py` lays every photo of every mission on one page, the ones to take again framed in red. The view of each mission (`ui/photos/<mission>/scene.webp`) was chosen by eye among a dozen taken over the places where people gather (`test=20 start M01 scenes` in `settings.ini`, written to `ui/photos/_scenes` in the game's folder).

`tools/publish.py` publishes a release (the archive the mod's own update downloads and checks; [miniz](https://github.com/richgel999/miniz), MIT, reads it).

The tutorial (M00, Death of a Showman) and Requiem (M13), the campaign's ending, are left out of the roulette.
