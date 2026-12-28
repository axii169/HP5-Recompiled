# HP5 Recompiled

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

**Harry Potter and the Order of the Phoenix** for Windows x64. This unofficial port uses [ReXGlue](https://github.com/rexglue/rexglue-sdk) to recompile the Xbox 360 version on your PC from your own copy of the game.

[**Download the launcher**](https://github.com/axii169/HP5-Recompiled/releases/latest) · [Installation](#installation) · [Updating](#updating) · [Build from source](BUILD.md) · [Report a bug](https://github.com/axii169/HP5-Recompiled/issues/new)

## How to play

Use your own Xbox 360 disc image or the extracted folder containing `default.xex` and the BIG archives. Allow 22 GiB of free space.

- **RecompLauncher** — Select the US or European copy with the original English files in Easy Setup. Press **Play** after compilation. For a [local build](BUILD.md#recomplauncher-zip), enable **Settings → Developers → Developer tools**, choose **Add a build** and select the extracted folder containing `recomplauncher.json`.
- **Standalone** — Run `HP5.Launcher.exe` and follow the [installation instructions](#installation). Use this version for the additional language packs, PC button artwork and notification sound.

The portable ZIP builds offline in English. RecompLauncher handles updates and can supply the optional NVIDIA DLSS runtime for DLAA. Its data folder contains `saves`, `settings/hp5.toml`, `logs`, `cache` and the generated `game` folder. Keep it separate from the standalone installation.

![Hogwarts in HP5 Recompiled with DLAA enabled](hogwarts.png)

## Features

- **Frame rate.** Choose 30 FPS, 60 FPS or an uncapped frame rate for gameplay and menus. The simulation runs at the same speed in all three modes. Pre-rendered videos play at 30 FPS.
- **Graphics.** Set the rendering resolution independently of the window size. The port supports fullscreen mode, VSync, 16× anisotropic filtering, FXAA, SMAA, FSR 3.1 Native AA and DLAA on compatible GeForce RTX cards. You can toggle bloom, ambient occlusion (GTAO), depth of field during dialogue and color grading inspired by the fifth film. The port also increases draw distance and improves shadow quality.
- **Languages.** The game text and launcher are available in English, Russian, German, French, Spanish and Italian. Choose English or Russian voices independently of the text language. The Russian text and voice acting come from the PC version.
- **Controls.** The game switches automatically between a controller and keyboard and mouse. It shows the original PC icons for keyboard and mouse controls and PlayStation button prompts for DualShock and DualSense controllers. You can turn off vibration in the settings.
- **Achievements.** The pause menu lists the 41 Xbox 360 achievements with their original icons. Progress is stored locally. The portable build also reports native unlocks to [Recomp Achievements](https://github.com/elripalda/RecompAchievements). Existing unlocks count as earlier progress. Opening the debug menu makes the session Casual.

![Game settings with Russian text and English voices](options.png)

## Updating

RecompLauncher manages the portable ZIP. Keep its data folder so updates can reuse the game files without asking for your disc again.

If you have 0.6.6, 0.7 or 0.7.1, close the game and replace the old launcher next to the `Game` folder with the [latest launcher](https://github.com/axii169/HP5-Recompiled/releases/latest). Run it and click **Update game**. You don’t need the ISO again. Your saves and settings will be preserved.

## Installation

These steps apply to the standalone launcher.

You’ll need Windows x64, an internet connection during installation, 22 GiB of free space and your own **Xbox 360** copy of the game as an ISO or an extracted game folder.

1. Download **HP5.Launcher.exe** from the [latest release](https://github.com/axii169/HP5-Recompiled/releases/latest). Save it in a separate folder you can write to.
2. Run the launcher and drag your ISO or extracted game folder into the window. The launcher automatically detects a single ISO placed next to it.
3. Choose the launcher language and click **Install game**. The launcher checks your files, downloads the build tools (637 MB) and builds the game. Selecting Russian adds a 728 MB voice download. If the English assets in your copy were replaced, the launcher downloads another 361 MB to restore them.
4. When the build finishes, click **Play**.

Russian subtitles work with English audio without the voice download. To add Russian voices later, switch the launcher language to Russian. Once the download finishes, select the voice language in the game settings. Restart the game after changing the text language, voice language or rendering resolution.

Saves are stored in `Game/saves`. Back up this folder before moving the game.

<details>
<summary>Disc compatibility and troubleshooting</summary>

Tested editions have Title ID `45410819` and Media ID `1CA0ED5C` or `3FD5397D`. Modified executables and damaged archives may prevent installation. The launcher only accepts Xbox 360 game files.

If installation stops, check `.hp5-cache/install.log` next to the launcher. If compilation has started, also check `build.log`. When reporting a bug, include the port version, game edition, graphics card and the step where the problem occurred. Remove personal file paths from logs before sharing them. Please leave out the ISO and game files.

</details>

---

An independent fan project with no affiliation to Electronic Arts or Warner Bros. An original Xbox 360 copy of the game is required.
