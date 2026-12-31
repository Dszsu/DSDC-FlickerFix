# DSDC-FlickerFix

**English** | [简体中文](README.zh-CN.md)

A lightweight, reversible `dxgi.dll` proxy mod that fixes high-frequency UI, menu, text, and HUD flickering in *Death Stranding Director's Cut* — with optional, config-gated softening for harsh 3D `FlickerLight` strobing and legacy DLSS parameter modernization.

All vtable slots, RTTI field offsets, and NGX pointers are **resolved dynamically at runtime** (no hardcoded build RVAs), and `DeathStranding.exe` is **never modified on disk**.

## Default Behavior

Out of the box, **only the UI & HUD flicker fixes are enabled**. Optional visual tweaks are disabled by default and can be turned on in `ds_uiflicker_fix.ini`.

| Feature | Default | INI Switch | Notes |
| --- | :---: | --- | --- |
| Menu / Text UI Flicker Fix | **ON** | `FixAllAlphaFlickerLoops=1` | Flattens looping 30 Hz step-interpolated opacity flicker (`softblink`, `hardblink`, map/delivery text & icons) |
| HUD Prompt & Ring Flicker Fix | **ON** | `FixHudBlinkers=1`, `FixHudStrobeBursts=1` | Flattens short looping `DSUIHUD*BlinkerAnimation` flicker (e.g. zoom ring, prompt glows) and smooths 1-frame strobe bursts |
| 3D `FlickerLight` Softening | OFF | `SoftenFlickerLights=1` | Smooths harsh jitter lights (e.g. private room blue hologram/wall light); `FlickerLightSteady=1` locks at `1.0` |
| DLSS Parameter Modernization | OFF | `DlssTweaks=1` | Updates legacy DLSS 2.3.7 defaults (`AutoExposure=1`, disables `DoSharpening`, `Preset K`); respects in-game sharpening slider (`DlssForceNeutralSharpness=0`) and keeps normal upscaling (`DlssForceDLAA=0`) |

> **Note:** The rotating loading-screen 5-point star flash is baked into its own widget/sprite animation rather than `ElemBlinker` and is intentionally left untouched.

## Installation

> **Important:** Copy **both** `dxgi.dll` **and** `ds_uiflicker_fix.ini` into the game directory together.

1. Download the latest release zip (`DSDC-FlickerFix_v1.0.0.zip`).
2. Extract **both** `dxgi.dll` and `ds_uiflicker_fix.ini` next to `DeathStranding.exe`:
   - **Epic Games:** `...\DeathStrandingDC\`
   - **Steam:** `...\Steam\steamapps\common\DEATH STRANDING DIRECTORS CUT\`
3. *(Optional)* Edit `ds_uiflicker_fix.ini` if you want to enable `SoftenFlickerLights=1` or `DlssTweaks=1`.
   - For `DlssTweaks=1`, updating `nvngx_dlss.dll` to **3.10+** (e.g., via NVIDIA App or DLSS Swapper) is recommended. Back up the original file first. **This mod does not bundle NVIDIA DLLs.**
4. Launch the game normally.

## Uninstallation

Delete `dxgi.dll`, `ds_uiflicker_fix.ini`, and (if created) `ds_uiflicker_fix.log` from the game directory.

## Configuration

All options are documented inside `ds_uiflicker_fix.ini` (supports ASCII and UTF-8 with or without BOM).

- Set `Log=1` to write `ds_uiflicker_fix.log` next to `dxgi.dll` and inspect dynamically resolved addresses and active fixes.
- **GPU Vendor Support (NVIDIA / AMD / Intel):** The UI, HUD, and `FlickerLight` fixes operate purely on Decima engine CPU data with **zero NVIDIA/DLSS dependency**, so they work identically on AMD, Intel, and NVIDIA GPUs. If `DlssTweaks=1` is enabled on a non-NVIDIA GPU (or with DLSS off), the NGX watcher exits quietly without touching any graphics API (no VendorId hard-block, so DLSS-wrapper tools like OptiScaler still work if desired).
- **Compatibility with ReShade / Special K:** Rename the other tool's `dxgi.dll` to `dxgi_chain.dll` and set `ChainLoadDll=dxgi_chain.dll` in `ds_uiflicker_fix.ini`.
- **Other game builds:** Uses Decima RTTI, PE `.pdata` call-graph traversal, and NGX string xrefs. Verified on Epic Games DS DC `1.004.0` (`dsq 179/4027081`); gracefully skips any unresolved subsystem and acts as a transparent `dxgi.dll` proxy on non-DS processes.

## Building from Source

Requires Visual Studio Build Tools (x64 MSVC, C++17):

```bat
build.bat         :: builds dxgi.dll (/W4 /O2)
build.bat test    :: builds dxgi.dll + runs offline resolver test against DeathStranding.exe
```

## Release Checklist

When publishing a GitHub Release archive, include both files together at the archive root:
- `dxgi.dll`
- `ds_uiflicker_fix.ini`
- `README.md` / `README.zh-CN.md` (optional)

## License

Licensed under the [GNU General Public License v3.0](LICENSE) (GPL-3.0).
