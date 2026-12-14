# AC Unity DLSS

This mod replaces TAA in Assassin’s Creed Unity with NVIDIA DLAA using the game’s depth data and character motion.
DLSS 5 Neural Rendering is optional. **Experimental · Windows · RTX · single-player only.**

**Ask your agent**

```text
Install AC Unity DLSS v0.2.0. Check compatibility, ask before replacing mods, verify and show how to uninstall. Use the agent guide at https://github.com/TheWeaklessOne/ac-unity-dlss/releases/tag/v0.2.0
```

**[Install manually](#install)** — Close the game, extract the [v0.2.0 ZIP](https://github.com/TheWeaklessOne/ac-unity-dlss/releases/download/v0.2.0/AC-Unity-DLSS-v0.2.0.zip) outside the game folder and run `INSTALL.cmd`.
Press Enter for DLAA. Check `dlss5-feed.log` for `feature ready` after a minute in Paris.

**[Agent guide](AGENTS.md)** · [Requirements](#requirements) · [Update or remove](#update-or-remove) · [Report a bug](#issues-and-contributions)

Also on Nexus Mods: [AC Unity DLSS](https://www.nexusmods.com/assassinscreedunity/mods/533). Companion pack: [HD UI Icons and Hair](https://www.nexusmods.com/assassinscreedunity/mods/534) (AI-upscaled interface and hair textures).

## What is different from other ACU DLSS mods

Generic DLSS and DLSS 5 injectors work on the finished frame, where the HUD is already drawn and motion has to be
estimated. Here:

- The in-game **FXAA** setting turns out to enable the console TAA pipeline. The hook takes depth and camera
  matrices from that pass and runs DLAA in its place.
- The game's 2-phase jitter is replaced with a 16-phase Halton sequence, so DLAA accumulates real sub-pixel detail.
- Motion vectors for the static world come from depth and the exact camera matrices.
- **Character motion vectors:** skinned vertex shaders are rewritten in memory (DXBC patching) to run twice, once
  with the previous frame's bones and camera and once with the current ones. Their pixel shaders get an extra render
  target that receives the screen motion, so moving NPCs and Arno have true per-pixel motion instead of camera-only
  vectors.
- DLSS runs where the game's TAA used to run, before the UI, so the HUD stays sharp and untouched.

## Screenshots

Same frame in the Saint-Denis market, switched live: `enabled=0/1` in `acu-hook.cfg` (game TAA vs DLAA) and F6
(Neural Rendering). 2560x1440, crops enlarged 2x. The HUD is identical in all three.

![Roofs and chimneys: the game's TAA smears thin geometry, DLAA keeps it](docs/img/acu-zoom4.png)
![Facade and market stalls](docs/img/acu-zoom1.png)
![Barrels and cobblestones next to Arno](docs/img/acu-zoom3.png)
![Market crowd (people move between captures)](docs/img/acu-zoom2.png)

Full frames: [TAA](docs/img/acu-taa.jpg) / [DLAA](docs/img/acu-dlaa.jpg) / [DLAA + NR](docs/img/acu-nr.jpg).

## Results at 1440p (RTX 4080 Super)

| Setup | Frame rate in Paris |
|---|---|
| Game without mods | 117–137 fps |
| DLAA without NR | about 105 fps (Saint-Denis market) |
| DLAA + DLSS 5 NR at full resolution | 60–70 fps (about 58 in cutscenes) |
| DLAA + DLSS 5 NR at 67% NR resolution (default) | about 94 fps |

Sharpness measured on still frames: ground detail about 2.6 times higher than the game's TAA, buildings about 1.5
times. Frames were captured at different moments, so treat these as rough numbers.

## Requirements

- Assassin's Creed Unity 1.5.1, Steam. The installer warns on a different `ACU.exe`; the hook finds shaders by hash.
- An NVIDIA RTX GPU.
- Only for Neural Rendering (optional): your own `nvngx_dlssnr.dll` 310.9.16. It is not included.
  - RTX 50: NVIDIA's signed DLL, as shipped by games with DLSS 5 support.
  - RTX 20/30/40: the signed DLL fails there (`0xbad00001`). Build the compatibility DLL from it with
    [openNR](https://github.com/clshortfuse/openNR) (profile `compat-fp16-310.9.16`). Its output (SHA-256
    `CDFA6C1E…`) is the one this mod was tested with.
- No other ReShade or DLSS mod in the game folder.

## Install

1. Download [`AC-Unity-DLSS-v0.2.0.zip`](https://github.com/TheWeaklessOne/ac-unity-dlss/releases/download/v0.2.0/AC-Unity-DLSS-v0.2.0.zip) from the [v0.2.0 prerelease](https://github.com/TheWeaklessOne/ac-unity-dlss/releases/tag/v0.2.0).
   Check its [SHA-256](https://github.com/TheWeaklessOne/ac-unity-dlss/releases/download/v0.2.0/AC-Unity-DLSS-v0.2.0.zip.sha256) before extracting outside the game folder. GitHub’s source archives omit the built mod.
2. Close the game.
3. Run `INSTALL.cmd`. Press Enter for DLAA only, or paste the path to your `nvngx_dlssnr.dll` to add Neural
   Rendering. In PowerShell:

   ```powershell
   .\acu-dlss.ps1 install                                          # DLAA only
   .\acu-dlss.ps1 install -NrDll "C:\path\to\nvngx_dlssnr.dll"     # DLAA + DLSS 5 Neural Rendering
   ```

The installer finds the game through Steam (or takes `-GamePath`), copies the files from `payload\`, downloads
NVIDIA's `nvngx_dlss.dll` and checks its SHA-256. With `-NrDll` it also downloads the RenoDX DLSS 5 add-on (SHA-256
checked) and copies your NR DLL. `.\acu-dlss.ps1 nr-on -NrDll <path>` and `nr-off` add or remove Neural Rendering
later (game closed). In
`Documents\Assassin's Creed Unity\ACU.ini` it sets `AntiAliasingMode=1` (FXAA, required) and `WindowMode=1`
(borderless: in exclusive fullscreen one Alt-Tab halves the frame rate for the rest of the session, with or without
mods). It stops if any of its files is already in the game folder.

Keep anti-aliasing on **FXAA** in the graphics menu: it is the only mode with the TAA pass the hook replaces.

## Update or remove

To upgrade from [v0.1.0](https://github.com/TheWeaklessOne/ac-unity-dlss/releases/tag/v0.1.0), keep the old folder and your NR DLL if you use it.
Close the game. Back up your edited `acu-hook.cfg` and `ReShade.ini`.
Run `UNINSTALL.cmd` from the installed version’s folder to restore the two saved `ACU.ini` values. Check any warnings about files left behind. If you’re removing the mod permanently, select your preferred anti-aliasing mode in the game.
For an update or rollback, extract the desired version into a fresh folder and follow its own install guide.
Reapply custom settings selectively. Run `.\acu-dlss.ps1 status` in PowerShell to check the installed version.

## Use

- **F6** turns DLSS 5 Neural Rendering on and off in game (when NR is installed).
- `acu-hook.cfg` in the game folder is reread about once a second:

| Key | Default | Effect |
|---|---|---|
| `enabled` | 1 | 0 brings back the game's own TAA, for comparison |
| `sharpen` | 1 | the game's own sharpening on top of DLSS; 0 turns it off |
| `vel` | 1 | character motion vectors; 0 leaves camera-only vectors |
| `phases` | 16 | length of the jitter cycle |
| `lodbias` | -0.5 | texture mip bias, read at game start only; 0 removes it, below -0.5 risks shimmering |

Leave `jitter`, `jx`, `jy`, `mask` and `debug` as they are.

With NR installed, DLSS 5 settings live in `ReShade.ini`, section `[RenoDX.DLSS5]`. The shipped values: `NRPreset=2` (the newer model);
`NRResolutionScale=0.667`, which runs NR at 67% resolution (about 94 instead of 70 fps, with roughly 5% less
detail; 1 is full resolution, 0.5 makes cloth visibly soft); `NRLookMode=1`, `NRLookHalo=1`,
`NRLookHaloBrightSide=0`, which remove a halo NR draws around heads; and `NRLookShadows=0.7` with
`NRLookDarken=0.8`, which stop dark cloth from being crushed to black.

ReShade is used only to load the add-ons and hand DLSS the frame. Its overlay, FPS counter, screenshot keys and
effects are off. Do not change `PerformanceMode` in `ReShade.ini`: with it on, the guides for DLSS stop updating.

### ACUFixes

[ACUFixes](https://github.com/NameTaken3125/ACUFixes) works alongside. With DLSS loaded there is little free address
space near `ACU.exe`, and ACUFixes' loader can place its code caves out of `rel32` reach, which crashes the game the
first time one is called. `acu-guard.addon64` reserves 4 MB next to the game at start and hands it to the loader. It
does nothing without ACUFixes.

## Known limits

- Only skinned objects get real motion vectors. Carriages and foliage use camera-only vectors.
- Shader hashes belong to build 1.5.1. A game update can stop the hook from engaging.
- Frame rate roughly halves compared with the unmodded game (see the table above).
- Not tested: the Ubisoft Connect copy, other GPUs, 4K, ultrawide.

## Tested on

Windows 11, Ryzen 7 7800X3D, RTX 4080 Super, 2560x1440, borderless window, Steam build 1.5.1, November 2026.

## Build

`build.cmd` builds `acu-hook.addon64` and `acu-guard.addon64` (Visual Studio 2022+ C++ x64 tools; it downloads the
ReShade 6.8.0 add-on headers into `build\`). The patched DLSS5-Feeder add-on is built from upstream plus
`src\dlss5-feed.patch`: see `tools\build-feeder.md`.

| File | What it is |
|---|---|
| `src\acu_hook.cpp` | the ReShade add-on: finds the TAA and sharpen passes by shader hash, replaces the jitter, publishes depth, camera and velocity to the feed shader, skips the game's TAA |
| `src\acu_vel.inl` | character motion vectors: previous-frame instance pairing and the extra velocity target |
| `src\dxbc_patch.h` | minimal DXBC rewriter that adds the previous-position output to skinned vertex shaders and the velocity output to their pixel shaders |
| `src\acu_guard.cpp` | the ACUFixes address-space guard |
| `src\DLSS5_Feed.fx` | builds DLSS guides (motion, depth, mask) from the textures the hook publishes |
| `src\dlss5-feed.patch` | jitter and handshake exports for DLSS5-Feeder |

## Issues and contributions

[Search existing reports](https://github.com/TheWeaklessOne/ac-unity-dlss/issues?q=is%3Aissue) before [opening an issue](https://github.com/TheWeaklessOne/ac-unity-dlss/issues/new).
Include the mod version, game build and store, GPU and driver, rendering mode, steps to reproduce,
and what you expected and saw. Share only relevant lines from `acu-hook.log` and `dlss5-feed.log`.
Remove usernames and personal paths.

For a fix, fork the repo, branch from `main`, [build](#build) and follow the [test instructions](AGENTS.md#develop-and-release).
Open a focused PR against `main` with the issue link, what changed and what you tested. Distinguish scratch installs
from in-game tests. Leave game files and NVIDIA DLLs out of the PR.

## Credits

- [DLSS5-Feeder](https://github.com/jlrouzies-fr/DLSS5-Feeder) by Jean-Laurent Rouzies feeds DLSS from ReShade.
- [RenoDX](https://github.com/clshortfuse/renodx) by clshortfuse, and the RenoDX DLSS 5 add-on, run Neural
  Rendering. openNR, also by clshortfuse, makes it work on RTX 20/30/40.
- [ReShade](https://reshade.me) by crosire.
- [ACUFixes](https://github.com/NameTaken3125/ACUFixes) by NameTaken3125.

The hook, the motion-vector work and the scripts were written with AI coding agents (OpenAI Codex, then Claude Code),
directed and tested in game by TheWeaklessOne.

## License

MIT (see `LICENSE`). Third-party components keep their own licenses: see `licenses/THIRD-PARTY-NOTICES.md`.
