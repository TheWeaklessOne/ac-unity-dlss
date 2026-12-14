# AGENTS.md: AC Unity DLSS

Operating notes for AI agents that install, troubleshoot, review or develop this project. Humans: start at
[README.md](README.md).

## Get the v0.2.0 build

Use the [v0.2.0 prerelease](https://github.com/TheWeaklessOne/ac-unity-dlss/releases/tag/v0.2.0). GitHub’s latest stable release endpoint skips prereleases.
Download [`AC-Unity-DLSS-v0.2.0.zip`](https://github.com/TheWeaklessOne/ac-unity-dlss/releases/download/v0.2.0/AC-Unity-DLSS-v0.2.0.zip) and [its checksum](https://github.com/TheWeaklessOne/ac-unity-dlss/releases/download/v0.2.0/AC-Unity-DLSS-v0.2.0.zip.sha256).
In PowerShell, compare `(Get-FileHash .\AC-Unity-DLSS-v0.2.0.zip -Algorithm SHA256).Hash` with the first field
of the checksum file, ignoring case. Stop on mismatch. Extract outside the game folder, open `AC-Unity-DLSS\`
and check that `manifest.json` reports `0.2.0`. Run the following commands there in Windows PowerShell 5.1 or PowerShell 7.

In the original ZIP and source tag, `AGENTS.md` incorrectly lists v0.1.0. The manifest and installer identify v0.2.0.

## What this is

A mod for **Assassin's Creed Unity** (PC, Steam app 289650; AnvilNext, DirectX 11) that replaces the game's TAA with
**NVIDIA DLAA** fed by the game's own depth and camera matrices, adds **per-character motion vectors** (skinned vertex
shaders are rewritten in memory to also run with the previous frame's bones), and optionally runs **DLSS 5 Neural Rendering**
on top, all before the UI is drawn.

- Stack, all ReShade add-ons: ReShade 6.8.0 (`dxgi.dll`) → `acu-hook.addon64` (this project) → patched
  DLSS5-Feeder (`dlss5-feed.addon64`, DLAA) → NVIDIA NGX. Optional NR: the RenoDX DLSS 5 add-on
  (`renodx-dlss5.addon64`) hooks the Feeder's DLSS evaluation and runs Neural Rendering. Without it the Feeder runs
  plain DLAA (verified in game: `feature ready: 2560x1440 DLAA` with no `nvngx_dlssnr.dll`, about 105 fps).
- `acu-guard.addon64` (this project) keeps ACUFixes' code caves within rel32 reach of `ACU.exe`. Harmless without
  ACUFixes.
- Single-player only. Status: experimental, v0.2.0. Verified on one PC: Windows 11, RTX 4080 Super, 2560x1440,
  Steam build 1.5.1.

## Facts an installer needs

| Item | Value |
|---|---|
| Game executable | `ACU.exe`, Steam 1.5.1, SHA-256 `9725F1FB…` (full value in `manifest.json`) |
| Game folder (Steam default) | `C:\Program Files (x86)\Steam\steamapps\common\Assassin's Creed Unity` |
| Game settings file | `Documents\Assassin's Creed Unity\ACU.ini` |
| Required settings | `AntiAliasingMode=1` (the "FXAA" option, which is really the console TAA path the hook replaces); `WindowMode=1` (borderless) recommended. The installer sets both and backs up `ACU.ini` |
| GPU | NVIDIA RTX |
| NR runtime (optional) | `nvngx_dlssnr.dll` 310.9.16, only for Neural Rendering, supplied by the user. RTX 50: NVIDIA's signed DLL (SHA-256 `2BC19BC0…`). RTX 20/30/40: the openNR `compat-fp16-310.9.16` build (SHA-256 `CDFA6C1E…`); the signed DLL fails there with `0xbad00001`. Never fetch one from an unofficial mirror on the user's behalf; ask for the file. |
| Downloaded by the installer | NVIDIA `nvngx_dlss.dll` 310.9.16 (NVIDIA/DLSS); with NR also the RenoDX DLSS 5 add-on 10.8.0 (RankFTW/rhi-repo release); pinned by SHA-256 |
| Bundled in `payload\` | ReShade 6.8.0 `dxgi.dll` (unmodified, BSD-3), patched DLSS5-Feeder (MIT), this project's add-ons, configs, `reshade-shaders\Shaders\DLSS5_Feed.fx` |
| Files written to the game folder | everything in `payload\`, `nvngx_dlss.dll`, `acu-dlss.install.json` (install record); with NR also `renodx-dlss5.addon64`, `nvngx_dlssnr.dll` |

## Install procedure

1. Preflight. Stop and report to the user if any check fails.
   - The game is not running: `Get-Process ACU -ErrorAction SilentlyContinue` returns nothing.
   - `.\acu-dlss.ps1 status` finds the game; otherwise ask for the folder with `ACU.exe` and pass `-GamePath`.
   - `status` prints whether `ACU.exe` is the tested build. If not, tell the user the hook may not engage.
   - No `dxgi.dll`, `ReShade.ini`, `reshade-shaders\` or `*.addon64` from another mod is in the game folder. If there
     is, ask before removing anything.
2. Ask the user whether they want DLSS 5 Neural Rendering. If yes, ask for the path to their `nvngx_dlssnr.dll`.
3. Install: `.\acu-dlss.ps1 install` (DLAA only) or `.\acu-dlss.ps1 install -NrDll "<path>"`. Relay any warning it
   prints.
4. Verify after the user plays ~1 minute in Paris (or you launch the game):
   - `acu-hook.log` has `feed exports jitter=` (handshake with the Feeder), `TAA target format`, and periodic
     `N: patched … skin … psfail 0` lines.
   - `dlss5-feed.log` has `feature ready: <width>x<height> DLAA`.
   - With NR installed, F6 toggles Neural Rendering in game; `enabled=0` in `acu-hook.cfg` brings back the game's TAA within ~1 s.

## Update or roll back

Check `.\acu-dlss.ps1 status` first. If the requested version is already present, verify it in place.
To change only Neural Rendering, use `nr-on` or `nr-off` below without reinstalling.
For a version change or reinstall, confirm removal with the user, close the game and follow [Update or remove](README.md#update-or-remove).
Keep the previous package and settings for rollback. Stop on unexpected leftovers. After reinstalling,
check the version with `status` and repeat the in-game checks above. Report any checks still pending.

## Operate

| Goal | How |
|---|---|
| NR on/off in game | F6 (only with NR installed) |
| Add / remove NR (game closed) | `.\acu-dlss.ps1 nr-on -NrDll "<path>"` / `.\acu-dlss.ps1 nr-off` |
| A/B with the game's TAA | `enabled=0/1` in `acu-hook.cfg` (live) |
| Character motion vectors off | `vel=0` in `acu-hook.cfg` |
| NR resolution | `NRResolutionScale` in `ReShade.ini` `[RenoDX.DLSS5]` (0.667 default; 1 = full, slower) |
| Remove everything | `.\acu-dlss.ps1 uninstall` (restores the two `ACU.ini` values) |

Do not change `PerformanceMode` in `ReShade.ini`: with it on, the DLSS guides stop updating.

## Troubleshooting

| Symptom | Likely cause | What to do |
|---|---|---|
| Installer refuses: files already present | Another ReShade/DLSS mod | List them to the user; remove only with consent |
| No `acu-hook.log` | ReShade did not load add-ons | Check `dxgi.dll` hash against `manifest.json`; it must be the add-on build |
| `no DLSS frame, game TAA runs` keeps repeating | Anti-aliasing is not FXAA, or a different game build | Set `AntiAliasingMode=1`; check the exe hash |
| No `feature ready … DLAA` in `dlss5-feed.log` | NGX could not create DLSS | Check `nvngx_dlss.dll`; collect `dlss5-feed.log` |
| NR does nothing | Wrong `nvngx_dlssnr.dll` for the GPU | Signed DLL on RTX 20/30/40 does not work; use the openNR build |
| Crash on entering an ACUFixes code cave | `acu-guard.addon64` missing | Reinstall; keep the guard next to the other add-ons |
| Exclusive fullscreen halves FPS after Alt-Tab | Game behaviour, not the mod | Keep `WindowMode=1` |

## Safety rules for agents

- Do not overwrite or delete files you did not install; `acu-dlss.install.json` lists what this mod owns.
- Do not redistribute NVIDIA DLLs; do not fetch `nvngx_dlssnr.dll` from third-party hosts without the user's choice.
- Third-party texture mods (Better LOD, 4K Characters) forbid redistribution: link to them, never bundle them.
- Close the game before install or uninstall.

## Repository map

| Path | Purpose |
|---|---|
| `src/acu_hook.cpp` | ReShade add-on: TAA and sharpen passes by shader hash, jitter replacement, depth/camera/velocity to the feed shader |
| `src/acu_vel.inl` | Character motion vectors: previous-frame instance pairing, extra velocity render target |
| `src/dxbc_patch.h` | Minimal DXBC rewriter for skinned VS/PS |
| `src/acu_guard.cpp` | ACUFixes address-space guard |
| `src/DLSS5_Feed.fx` | Builds DLSS guides (motion, depth, mask) from the hook's textures |
| `src/dlss5-feed.patch` | DLSS5-Feeder 1.19.0 @ `16cb194`: jitter and handshake exports (`tools/build-feeder.md`) |
| `acu-dlss.ps1`, `manifest.json` | Installer; pinned downloads, payload hashes, required `ACU.ini` keys |

TAA shader hashes are in `k_taa[]` in `acu_hook.cpp`; a game patch that changes them stops the hook.

## Issues and contributions

Follow [Issues and contributions](README.md#issues-and-contributions). Check both open and closed issues
and [pull requests](https://github.com/TheWeaklessOne/ac-unity-dlss/pulls?q=is%3Apr) first. Reproduce the problem where possible.
Keep logs private until redacted. Submit only when the user requests it.

## Develop and release

- Build: `build.cmd` (VS 2022+ C++ x64; downloads ReShade 6.8.0 add-on headers). The Feeder is built separately.
- Test install/uninstall on a scratch folder with a copy of `ACU.exe` and `-IniPath <copy of ACU.ini>`.
- Release: update `manifest.json` hashes and `version`, zip `payload`, `licenses`, `acu-dlss.ps1`, `manifest.json`,
  `INSTALL.cmd`, `UNINSTALL.cmd`, `LICENSE`, `README.md`, `AGENTS.md`, attach with a `.sha256` to a GitHub release.
- Before tagging, check that the commit contains the guide, the manifest version matches the tag and all
  download links name the intended release assets. Package the docs from that commit. Check the ZIP contents,
  checksum and install steps against the published assets. Link the matching guide in the release notes.
- Commits use the GitHub noreply address.
