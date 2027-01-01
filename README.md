<div align="center">

<img src="docs/icon.png" alt="Gangstar: Miami Vindication" width="120" height="120">

# Gangstar: Miami Vindication for PC

**Explore Miami on Windows with a mouse and keyboard.**

[![PC version](https://img.shields.io/badge/release-v1.1.0-4de7ca?style=for-the-badge&labelColor=313f53)](https://github.com/BossKnew/Gangstar-MV-PC-Port/releases/tag/v1.1.0)
[![Windows x64](https://img.shields.io/badge/platform-Windows%20x64-8cc8eb?style=for-the-badge&labelColor=313f53)](#requirements)
[![MIT](https://img.shields.io/badge/license-MIT-fa99eb?style=for-the-badge&labelColor=313f53)](https://github.com/BossKnew/Gangstar-MV-PC-Port/blob/main/LICENSE)

**[English](README.md)** | [Deutsch](docs/readme/README_de.md) | [Español](docs/readme/README_es.md) | [Français](docs/readme/README_fr.md) | [日本語](docs/readme/README_ja.md) | [한국어](docs/readme/README_ko.md) | [Português](docs/readme/README_pt.md) | [Русский](docs/readme/README_ru.md) | [简体中文](docs/readme/README_zh-Hans.md) | [繁體中文](docs/readme/README_zh-Hant.md)

<img src="docs/gmv-menu.png" alt="Main menu" width="49%"> <img src="docs/gmv-drive.png" alt="Miami’s skyline reflected in the water beside a flame-painted car" width="49%">

</div>

> [!NOTE]
> **Special thanks** to [@Adriansyah101](https://github.com/Adriansyah101). Their project [GangstarMiamiVindication-PC-Port](https://github.com/Adriansyah101/GangstarMiamiVindication-PC-Port) was a valuable reference for this port.

## ✨ Highlights

- **Up to 4K at 30 or 60 FPS**, with borderless fullscreen and VSync. The frame cap drops to 30 FPS in the background and 10 FPS when minimized.
- Choose **FSR 3 or XeSS** independently for upscaling and frame generation. Frame generation supports AMD Anti-Lag 2 or Intel XeLL. The multiplier depends on your GPU, up to 2× with FSR 3 and 6× with XeSS.
- Keep text and the HUD sharp at output resolution. Choose **SMAA 1x Ultra** or **4× MSAA** with alpha-to-coverage for foliage and fences, plus up to **16× anisotropic filtering**.
- **Enhanced reflections** restore the original car environment maps and add real-time screen-space reflections to paint and rippling water.
- **Day and night lighting** brings back the sun, moon and halos. Streetlights and windows light up at dusk. Add dynamic shadows for people and vehicles, distance and height fog, SSAO and bloom.
- Raise **draw distance and NPC density** independently to **4×**. Longer views extend the sea. Higher density adds traffic, pedestrians and parked cars, with smooth fades for vehicles and pedestrians.
- **Smarter traffic** turns, follows and yields more naturally. Drivers can back out of gridlock, and cars settle smoothly when braking at low speed.
- Move diagonally and sprint with your weapon drawn. Raw mouse input controls the camera, which eases back behind the car after three seconds of mouse inactivity. Nearby gun shops, car rentals and repair shops appear on the minimap.
- Inspect scene depth and camera data with **F6** or motion vectors with **F7**.

<a name="requirements"></a>

## 💻 System requirements

- Windows 10 or 11 (x64), Direct3D 12 with Shader Model 6.0 and 4× MSAA, and Media Foundation with H.264 decoding.
- Your own legally obtained **Gangstar: Miami Vindication 1.0.0 for Mac (i386)**. Game files are not included.

## 📦 Installation

**v1.1.0** fixes a crash that could occur after the intro when an XInput controller was connected.

Download [GangstarMV-PC-1.1.0-Windows-x64.zip](https://github.com/BossKnew/Gangstar-MV-PC-Port/releases/download/v1.1.0/GangstarMV-PC-1.1.0-Windows-x64.zip) or [build from source](#build).

1. Extract the ZIP to a writable folder.
2. Place the complete `GangstarMV.app` folder next to `GangstarMV.exe`.
3. Run `GangstarMV.exe`. It builds `GMV.AOT64.exe` locally on first launch. Keep `GangstarMV.app` in place.

If you’re upgrading, extract the ZIP to a new folder and copy `UserData\saves` there. Let the launcher generate a fresh `GMV.AOT64.exe`.

<details>
<summary>Verify game files</summary>

Run `.\GangstarMV.exe --inspect .\GangstarMV.app` in the extracted folder to verify the game files without starting the game.

To select another copy, run `GangstarMV.exe --choose`.

**SHA-256** · `Contents/MacOS/GangstarMV`

`3f8a8b3f7ff91f65e9f207fe5892e1bc37a1fa79d4b34abc9ee1d9b954c41933`

</details>

## 🌐 Languages

The port uses the original language files. On Chinese-language Windows systems it requests Chinese first, with English as the fallback. The new **Graphics** panel uses English labels.

## 💾 Saves and settings

Back up `UserData\saves` before updating. The game saves at checkpoints.

| File | Contents |
| --- | --- |
| `Gangstar2.sav` | Game progress |
| `Gangstar2.preferences` | In-game preferences |
| `display.bin` | Resolution and fullscreen mode |
| `graphics.bin` | Frame cap, VSync and graphics settings |

## 🎮 Controls

| Action | Control |
| --- | --- |
| Move or drive | WASD |
| Sprint | Shift |
| Enter or exit a vehicle | F |
| Look around / aim / fire | Move mouse / right button / left button |
| Release the cursor temporarily | Alt |
| Open the map or go back | Esc |
| Confirm or advance dialogue | Enter / Space |
| Inspect depth and camera / motion vectors | F6 / F7 |

## 🖥️ Display and graphics

With no saved resolution, the game starts at **2560 × 1440** on displays at least 1440 pixels tall and **1280 × 720** on smaller displays. Choose from 1280 × 720, 1920 × 1080, 2560 × 1440 and 3840 × 2160.

| Menu | Settings (defaults in bold) |
| --- | --- |
| Video | **Windowed** · 30 / **60 FPS** · **VSync on** |
| Graphics 1/4 | Upscaling and frame generation **off** · **Quality** / Balanced / Performance |
| Graphics 2/4 | **4× MSAA** · **16× AF** · Reflections and shadows **on** |
| Graphics 3/4 | Density and draw distance **2×** · Fog and day/night lighting **on** |
| Graphics 4/4 | SSAO and bloom **on** |

Apply **Options → Video** changes with **OK**. **Options → Graphics** settings save automatically. Upscaling replaces native anti-aliasing. Frame generation can raise the displayed FPS above the render cap.

<a name="build"></a>

## 🛠️ Build from source

Place the complete `GangstarMV.app` folder in the repository root.

Install the Visual Studio x64 C++20 tools with MASM, Windows SDK with DXC, CMake 3.25+, Ninja and Rust (`x86_64-pc-windows-msvc`). Run in PowerShell from the repository root.

```powershell
.\Build.ps1
.\out\Release\GangstarMV.exe
```

<details>
<summary>Build options and optional SDKs</summary>

- Use `.\Build.ps1 -Bundle 'D:\Games\GangstarMV.app'` for a different location. Add `-Test` to run the tests.
- To enable FSR 3 or XeSS, place the corresponding SDK in `sdk\FidelityFX-SDK-2.4.0` or `sdk\XeSS-SDK-3.0.2` before building. Use `-SdkRoot` to change the parent directory.
- The first build needs Cargo to fetch the locked dependencies. Keep `GMV.AOT64.exe` and `translated.obj` local. Both contain translated game code.
- [Build the Windows ZIP](packaging/README.md) · `.\Build.ps1 -Portable -Test`

</details>

## 🧩 Compatibility

The build translates the Mac executable to x64 locally. Windows handles graphics and sound through Direct3D 12 and XAudio2. Gameloft Live and More Games are disabled. The full campaign has not been tested.

## ⚖️ License

The [MIT](LICENSE) license covers the original port code only. It grants no rights to the game, translated game code, artwork, icon, screenshots or fonts. [Third-party components](THIRD_PARTY_NOTICES.md) retain their own licenses.

This unofficial project is independent of Gameloft.
