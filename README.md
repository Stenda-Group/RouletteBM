<div align="center">

<img src="assets/banner.png" alt="RouletteBM — random contracts for Hitman: Blood Money" width="100%">

<br>

![Version](https://img.shields.io/badge/version-0.1.4-d7141e?style=for-the-badge&labelColor=111113)
![Game](https://img.shields.io/badge/Hitman-Blood%20Money-d7141e?style=for-the-badge&labelColor=111113)
![Requiem](https://img.shields.io/badge/Requiem%20mod-SDK%208-f2f2f2?style=for-the-badge&labelColor=111113)

**Random contracts for Hitman: Blood Money, as in the later games.**<br>
A mission, its targets, how each one dies and what 47 wears: the roulette decides, the game keeps score.

[Install](#install) · [A contract](#a-contract) · [Modes](#modes) · [Settings](#settings) · [Build](#build)

</div>

<table>
<tr>
<td width="50%"><img src="assets/home.jpg" alt="The roulette's sheet"></td>
<td width="50%"><img src="assets/contract.jpg" alt="A contract"></td>
</tr>
<tr>
<td align="center"><sub>A <b>Roulette</b> button in the game's main menu</sub></td>
<td align="center"><sub>A contract: two targets, an accident each, in 47's suit</sub></td>
</tr>
<tr>
<td width="50%"><img src="assets/mission.jpg" alt="The contract followed during the mission"></td>
<td width="50%"><img src="assets/instinct.jpg" alt="Instinct shows the contract's targets in red"></td>
</tr>
<tr>
<td align="center"><sub>Followed live, top right of the screen</sub></td>
<td align="center"><sub>Instinct shows the contract's targets in red</sub></td>
</tr>
</table>

## A contract

1. 🎰 **Draw** — pick a mode, then watch the roulette roll: the mission, then its targets, then how each one must die and what 47 must wear.
2. 🎯 **Read it** — one to three people of the mission, named as the game names them, with their face; the mission's own targets come up among the others, with no preference. The sheet scores the difficulty and gives a code to share the contract.
3. 🚀 **Accept** — the mission starts at once, without the game's briefing, behind Requiem's loading screen only. 47 brings exactly the contract's weapons (the Silverballer with its quietest silencer and nothing else).
4. 👁️ **Play** — top right of the screen, each target is ticked off as he dies, or crossed out with how he really died. Instinct shows the contract's targets in red, not the mission's, and the game's own objectives are the contract's. **B** opens the sheet at any moment, and once the contract is complete **Space** ends the mission (in one of the level's exits too), even with the level's own targets still alive; its statistics then lead straight back to the main menu.
5. ❌ **Fail for real** — a target killed the wrong way ends the mission on the game's own failure screen, which says what went wrong.

Each target dies by **fiber wire, Silverballer, any pistol, submachine gun, shotgun, assault rifle, sniper rifle, melee weapon, poison, an accident or the remote bomb**, in 47's suit or in clothes taken in the mission.

**Complications**, if you want them: Silent Assassin · kill only the targets · no bodies found · never spotted · no witnesses · no pacifications · no disguise change · the targets in a given order.

## Modes

| | 🗡️ **Assassin** (default) | 🎩 **Purist** | 🎲 **Freestyle** |
|---|---|---|---|
| | *The classic hitman* | *Silent Assassin, Suit Only* | *Anything goes* |
| **Clothes** | 47's suit for every target | 47's suit, no other clothes | Clothes of the mission, 47's suit among them |
| **Methods** | Silverballer, fiber wire, accident or poison | Fiber wire, poison or accident | At random, from the families you choose |
| **Rules** | Realistic complications, never the rating | Silent Assassin on Professional, no saves: one mistake breaks the contract | Your settings |

## Also

- 📸 **Photos from the game itself** — each target's face and each disguise, cut out, the weapons, and a view of each mission, taken in the game through Requiem's camera and shipped with the mod.
- 🌍 **The game's own words** — names and clothes as the game says them, in its language; the rest in English, French, Spanish, Italian or Russian.
- 📜 **History and streak** of the contracts played, the best Purist streak kept apart.
- ▶️ **Played in one go** — no restart, loading or saving in the pause menu during a contract (Requiem 0.1.8); each new session of the game starts on the sheet's home.
- 🔄 **Updates itself** — a new version is offered on the sheet and installed from there.
- 🪟 The sheet shows over the game, in a window or in fullscreen, and steps aside when the game is minimised.

The tutorial (M00, Death of a Showman) and the campaign's ending (M13, Requiem) are left out: the roulette draws among the eleven others.

## Settings

The sheet's **Settings** choose the number of targets, the most complications, the missions drawn, the mission's targets only, and for Freestyle the method families, whether each target gets a method and a disguise or leaves them to you, and 47's suit allowed or not. They also turn on or off the contract on screen during the mission, the sound effects, the start of the mission on accepting, the contract's weapons only, and the mission failed on a broken rule; the language is the game's or one of the five.

## Install

1. Install [Requiem](https://github.com/Stenda-Group/Requiem) 0.1.6 or later (SDK 5); from 0.1.7 the contract's targets are also red on the game's map (B), from 0.1.8 the pause menu leaves out restart, load and save, from 0.1.9 Space ends the mission once the contract is complete, and its statistics lead back to the main menu.
2. Download the [latest release](../../releases/latest) of RouletteBM and unzip it into the game folder (`...\steamapps\common\Hitman Blood Money`): you get `Requiem\mods\RouletteBM.dll` and the `Requiem\mods\RouletteBM` folder.
3. Start the game: **Roulette** is in the main menu.

The sheet needs the Microsoft Edge WebView2 Runtime, already part of Windows 10 and 11.

## Build

Visual Studio 2022 (C++, x86); `tools\get_webview2.ps1` once (the WebView2 SDK), then `tools\build.cmd --install`. The mod only talks to the game through Requiem's SDK, [`sdk/RequiemMod.h`](sdk/RequiemMod.h).

<details>
<summary><b>The missions' data and the photos</b></summary>

<br>

What each mission holds (its people, the clothes they would give 47) is recorded by the mod while the mission is played; `tools/roulette_missions.py` writes those recordings into `src/RouletteMissions.inc`.

The photos come from the game through Requiem's camera: **Photograph the mission** in the Roulette tab of the F9 menu takes the faces, suits and weapons of the mission still missing (the game stands still for a few seconds). `tools/collect_photos.py` copies them from the game's folder into `ui/photos`, which ships with the mod; faces and suits are cut out and framed alike on the way (`tools/cutout.py`, keeping the best of several sides when the mission was photographed with `test=10 photos takes` in `settings.ini`: `pip install onnxruntime` and the `u2net_human_seg.onnx` model of the rembg project in `tools/models`). `tools/review_photos.py` lays every photo of every mission on one page, the ones to take again framed in red.

The view of each mission (`ui/photos/<mission>/scene.webp`) was chosen by eye among a dozen taken over the places where people gather (`test=20 start M01 scenes` in `settings.ini`, written to `ui/photos/_scenes` in the game's folder).

`tools/publish.py` publishes a release: the archive the mod's own update downloads and checks.

</details>

## Credits

[Requiem](https://github.com/Stenda-Group/Requiem) · [WebView2](https://developer.microsoft.com/microsoft-edge/webview2/) · [miniz](https://github.com/richgel999/miniz) (MIT) · the cut-outs by [rembg](https://github.com/danielgatis/rembg)'s u2net_human_seg model through [ONNX Runtime](https://github.com/microsoft/onnxruntime) (tools only, not shipped)

<sub>A fan project, not affiliated with IO Interactive.</sub>
