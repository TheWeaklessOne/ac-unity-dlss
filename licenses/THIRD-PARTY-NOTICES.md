# Third-party notices

The release zip contains, besides this project's own add-ons and configuration:

| File | Project | License |
|---|---|---|
| `payload\dxgi.dll` | [ReShade](https://reshade.me) 6.8.0 with add-on support by crosire, the unmodified `ReShade64.dll` from the official installer | BSD-3-Clause (`ReShade.txt`) |
| `payload\dlss5-feed.addon64` | [DLSS5-Feeder](https://github.com/jlrouzies-fr/DLSS5-Feeder) 1.19.0 by Jean-Laurent Rouzies, patched (`src\dlss5-feed.patch`) | MIT (`DLSS5-Feeder.txt`) |
| `payload\reshade-shaders\Shaders\ReShade.fxh` | [reshade-shaders](https://github.com/crosire/reshade-shaders) by crosire | as published there |

`acu-dlss.ps1 install` downloads, checks against the SHA-256 in `manifest.json`, and copies:

| File | Source |
|---|---|
| `renodx-dlss5.addon64` | RenoDX DLSS 5 add-on 10.8.0 as hosted at [RankFTW/rhi-repo](https://github.com/RankFTW/rhi-repo/releases/tag/renodx-dlss5-10.8.0), built on [RenoDX](https://github.com/clshortfuse/renodx) (MIT, `RenoDX.txt`) |
| `nvngx_dlss.dll` | [NVIDIA DLSS SDK](https://github.com/NVIDIA/DLSS) v310.9.16, unmodified and signed by NVIDIA ([license](https://github.com/NVIDIA/DLSS/blob/main/LICENSE.txt)) |

`nvngx_dlssnr.dll` is neither shipped nor downloaded. The user supplies it.

No game files are distributed. The hook recognises the game's shaders by hash and patches their bytecode in memory
at load time.

None of these authors, NVIDIA or Ubisoft endorse this project.
