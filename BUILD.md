# Building HP5 Recompiled 0.7.2 beta

The [port](src/) includes the Windows host, game hooks, timing, input, menus and achievements. The [launcher](launcher/) handles installation, language selection and updates. [Renderer changes](renderer/) target ReXGlue v0.13.1. The [tools](tools/) directory contains utilities for preparing localization data and prompts.

## Windows x64

Use the **x64 Native Tools Command Prompt for VS 2022** with the C++ tools and Windows SDK installed. The bootstrap uses `cl.exe` and `rc.exe`. Choose a short, writable checkout path with room for an unpacked toolchain and build files.

1. Create an `inputs` directory at the root of this checkout.
2. Download [HP5.Launcher.exe from v0.7.2](https://github.com/axii169/HP5-Recompiled/releases/download/v0.7.2/HP5.Launcher.exe) and [kit-0.6.6.hp5](https://github.com/axii169/HP5-Recompiled/releases/download/packages-v0.6.6/kit-0.6.6.hp5) into it. Keep both filenames unchanged.
3. For the game build, copy `default.xex` from your own compatible Xbox 360 copy of Harry Potter and the Order of the Phoenix into `inputs`.
4. Run one of these commands from the repository root.

| Command | Output |
| --- | --- |
| `build.cmd launcher` | `out\HP5.Launcher.exe` only. No XEX required. |
| `build.cmd` | The launcher, `out\game\hp5.exe` and its runtime DLLs. |

[prepare.cpp](prepare.cpp) checks the two release downloads against pinned SHA-256 hashes. It reads the original launcher as a resource file to obtain artwork, data and the update payload. The kit supplies the build tools, SDK, runtime, icon and sound. ReXGlue generates the game-specific C++ locally from your executable. Both the Windows host and launcher compile from this checkout.

To test changes to the game, copy the contents of `out\game` into a **separate copy** of an installed Game directory with the game data present. The rebuilt launcher still installs the published 0.7.2 payload. Building it does not package local game changes or publish an update. For a clean rebuild, start with an empty `out` directory.

## Working on the renderer

The default build uses the release runtime. To modify the SDK itself, start with a clean checkout of [ReXGlue v0.13.1](https://github.com/rexglue/rexglue-sdk/tree/0834472ee354e10b90555019c89a921dc14369f0) including its submodules. From the HP5 repository root run

```bat
renderer\apply.cmd local\rexglue-source
```

This applies the [SDK patch](renderer/rexglue-0.13.1.patch) and copies the additional D3D12 headers, HLSL, embedded shaders and SMAA tables into that checkout. The script overwrites those additional files on each run. Edit them in `renderer` first. To regenerate the post-processing shader arrays, run `python renderer\compile-post.py` with Windows SDK `fxc.exe` on PATH.

Follow the upstream build instructions for the patched SDK. [hp5_native.h](renderer/hp5_native.h) expects the AMD FidelityFX API headers in `local\taa\ffx-api\include` and NVIDIA DLSS headers and NGX libraries in `local\taa\DLSS-main\include` and `local\taa\DLSS-main\lib\Windows_x86_64\x64`. Use an SDK build directory two levels below this repository root for the relative NGX library paths. Test matching rebuilt runtime DLLs in the separate game copy.

The localization and release packaging utilities use additional original resources and maintainer fixtures. Neither is required for the build above. Keep game archives, executables, generated game code, saves and local settings out of Git. See the [ReXGlue license](renderer/ReXGlue-LICENSE.txt) and the notices in the SMAA source files.
