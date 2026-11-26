# AE Hard Blur

**English** | [中文](README.zh-CN.md) | [日本語](README.ja.md)

Six displacement blur effects for Adobe After Effects, ported from the AviUtl script module
**T_RotBlur_Module** by ティム (Tim).

Each effect ships as its own `.aex` and appears under the **Hard Blur** category.

[![Latest release](https://img.shields.io/github/v/release/Justin186/ae-hard-blur?display_name=tag)](https://github.com/Justin186/ae-hard-blur/releases/latest) — **[Download the latest build](https://github.com/Justin186/ae-hard-blur/releases/latest)** (After Effects 2026, Windows x64)

---

## Effects

| Effect | What it does | Parameters |
|---|---|---|
| **Rotate Hard Blur** | Stepped rotation around a center, driven by a pseudo random staircase | Center, Blur Amount (deg), Bump, Random Width, Roundness, Base, Pattern |
| **Radial Hard Blur** | Stepped push/pull, banded by polar angle | Center, Blur Amount, Bump, Random Width, Roundness, Base, Pattern |
| **Directional Hard Blur** | Stepped displacement along a direction | Blur Amount, Bump Size, Angle, Random Width, Roundness, Base, Pattern |
| **Whirlpool Blur** | Swirl whose strength follows the radius | Center, Swirl Amount (deg), Variation |
| **Rotate Blur** | Smooth rotation blur | Center, Blur Amount (deg), Base Position, Downsample, Quality, Algorithm |
| **Radial Blur** | Smooth zoom blur | Center, Blur Amount, Base Position, Algorithm |

### Parameters

- **Center** – layer pixel coordinates; the AE default 50,50 maps to the layer center. Stable across preview resolutions.
- **Bump / Bump Size** – number of staircase steps from the center to the corner. Higher = finer bands.
- **Random Width** – random amplitude of the step heights; 100% = fully random.
- **Roundness** – eases the transition between steps; 0 = pure hard steps.
- **Base / Base Position** – shifts the whole blur range to one side.
- **Downsample** (Rotate Blur only) – 0 = highest sample density. Each step halves the number of accumulation passes: higher values render faster, with a slightly coarser result.
- **Quality** (Rotate Blur only) – High (default) samples with bilinear interpolation, matching AviUtl's high precision mode; Low uses nearest sampling, which is faster but snaps the bands to whole pixels.
- **Algorithm** (Rotate Blur / Radial Blur) – Multi pass (default) is the AviUtl style cascade; Single pass samples the arc once per pixel, which is several times faster and slightly softer.
- **Pattern** – random seed. Same value = reproducible; 0 = one seed per frame.
- **Variation** (whirlpool only) – 0 = angle ∝ (r/R)², 1 = angle ∝ r/R.
- **Keep Size** (checkbox, on by default) – checked, the layer keeps its size. Unchecked grows the canvas so the blur can spill outside the layer.
- **Border** (popup) – how out-of-frame samples are handled: Clamp (default, edge pixel, nothing is eaten), Reflect (mirrored continuation), Tile (repeats), Transparent (dropped, AviUtl parity; the edge gets stepped gaps).

## Behaviour

- **Out-of-frame samples** follow the **Border** popup: clamp/reflect/tile extend the picture before sampling, transparent drops those taps (the original module’s behaviour, which eats the frame edge). Colours are blended in premultiplied space, so soft alpha edges keep their colour.
- **Keep Size** off uses `PF_OutFlag_I_EXPAND_BUFFER` and grows the output buffer in `PF_Cmd_FRAME_SETUP`; After Effects cannot resize a layer, so this is the equivalent mechanism.
- **Smart Render is off**: the effect always samples the whole frame, so Smart Render brings no speed benefit and its pre-render cache once mis-bound parameters on keyframed renders. 32-bit projects are processed at 16 bpc.
- **Speed**: rotate-hard and whirlpool only need a radius-dependent angle, so they use a radius lookup table (0.25 px steps) instead of per-pixel trigonometry.

## Build

Requirements: Visual Studio 2022 (MSVC x64) and the After Effects SDK.
The project defaults to `D:\AE2026\AE_SDK`; adjust `AdditionalIncludeDirectories` and the PiPL tool path in
`HardRadialBlur/Win/HardRadialBlur.vcxproj` for your machine.

```powershell
# build all six .aex into bin\
.\HardRadialBlur\build.ps1

# copy them into the AE plug-ins folder (edit the path inside the script if needed)
.\HardRadialBlur\deploy.ps1
```

`build.ps1` invokes MSBuild once per effect (`/p:HrbEffectId=N /p:HrbName=xxx`) and verifies the
`EffectMain` export with `dumpbin`.

## Layout

```
HardRadialBlur/
├─ HrbCore.h / HrbCore.cpp     kernels (six effects, multi pass smooth blurs, radius LUT)
├─ HrbEffect.cpp              AE callbacks, per-effect parameters and entry point
├─ HrbPiPL.r                  PiPL resource (six names selected by HRB_EFFECT)
├─ Win/HardRadialBlur.vcxproj   reusable project, one effect per build
├─ build.ps1 / deploy.ps1
└─ deploy_when_closed.ps1     waits for AE to exit before copying
```

## Known limitations

- The smooth blurs use a pass count derived from "smallest outer step ≤ 0.5 px"; the original uses a `pow`
  formula that was not fully recovered, so the look is close but not guaranteed pixel-identical.
- After Effects cannot resize a layer, so "Keep Size" off grows the output buffer instead; with it on the layer keeps its size and out-of-frame samples clamp to the edge.
- 32-bit projects are processed at 16 bpc (see above).

## Credits

Algorithm by ティム (Tim), originally published as the AviUtl module **T_RotBlur_Module**.
This repository is a re-implementation on the After Effects SDK.
