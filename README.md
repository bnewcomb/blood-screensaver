# Blood Screensaver

A native Windows screensaver that drips glossy, physics-simulated crimson blood down your monitor — written in the **[Blood programming language](https://github.com/anomalyco/blood)** (`v0.0.24`).

![Blood Screensaver preview](docs/preview.png)

## Highlights

- **Pure Blood fluid simulation & renderer** (`sim.blood`, `rng.blood`, `cli.blood`, `settings.blood`, `bmp.blood`):
  - Scalloped crimson fluid curtain oozing from the top bezel
  - Viscous meandering rivulets with stick-slip surging, swollen teardrop leading bulbs, and detaching gravity streaks
  - Rising curved crimson pooling along the bottom edge
  - Old trails drain away as the screen fills, so it never ends up solid red
  - Full-resolution incremental heightfield with 3D normal-mapped wet specular highlights, meniscus edge darkening, Beer-Lambert crimson transmission, and subtle liquid-lens refraction over your live desktop
- **Native Windows `.scr` screensaver** (`csrc/win_host.c` via Blood `extern service WinHost`):
  - Captures your live virtual desktop across all monitors (DPI-aware) and drips blood directly over what is on screen
  - Supports standard Windows Screen Saver flags (`/s`, `/p <HWND>`, `/c`) and exits on mouse movement, mouse click, or any key press
  - Standalone x64 Windows GUI-subsystem `BloodDrip.scr` (~290 KB, zero console window flash)

## Download

Grab the prebuilt **`BloodDrip.scr`** binary from the [Releases](https://github.com/bnewcomb/blood-screensaver/releases) page, or build from source below.

## Quick Run

- **Fullscreen screensaver (drips over your live monitor):**
  ```powershell
  .\BloodDrip.scr /s
  ```
- **Fullscreen over dark obsidian glass:**
  ```powershell
  .\BloodDrip.scr /s /dark
  ```
- **Interactive windowed demo:**
  ```powershell
  .\BloodDrip.scr /w
  ```
  Windowed hotkeys:
  - `Space` — trigger a fresh blood surge wave
  - `D` — toggle between live desktop capture and dark obsidian glass
  - `R` — wipe the screen clean and restart
  - `Esc` / `Q` — quit
- **Settings dialog** (also opens when run with no arguments):
  ```powershell
  .\BloodDrip.scr /c
  ```
- **Headless preview frame dump (BMP):**
  ```powershell
  .\blood_screensaver.exe --dump-frame preview.bmp --frames 540 --seed 42
  ```

## Settings

Open them from **Settings...** in Windows Screen Saver Settings, or by right-clicking the `.scr` and choosing **Configure**. They are saved per user in `HKCU\Software\BloodDrip` and apply to fullscreen, windowed and preview modes. Command-line flags override them for one run.

| Setting | Flag | Range | Default |
|---|---|---|---|
| Amount of drips | `--amount N` | 50-200 (%) | 100 |
| Speed | `--speed N` | 50-200 (%) | 100 |
| Drip thickness | `--thickness N` | 50-200 (%) | 100 |
| Pool (how much of the screen blood may cover) | `--pool N` | 40-100 (%) | 75 |
| Background | `/dark` or `/live` | dark glass or live desktop | live |

As coverage reaches the **Pool** level, old trails thin out and fade while new drips keep falling. Coverage hovers around that level, and heavy settings can run a little over it. At 100, trails never drain and the screen eventually fills.

In the small preview pane, the live background is your wallpaper without open windows.

`--dump-frame` ignores saved settings, so its output depends only on its flags.

## Install as Your Windows Screen Saver

1. Right-click **`BloodDrip.scr`** in File Explorer and choose **Test** to preview it fullscreen, or **Install** to open Windows Screen Saver Settings with it selected.
2. To keep it permanently selectable in Windows Screen Saver Settings, copy `BloodDrip.scr` into `C:\Windows\System32\` from an Administrator prompt and select **BloodDrip** in **Change screen saver**.

## Build from Source (Windows x64)

### Prerequisites
- [Blood `v0.0.24+`](https://github.com/anomalyco/blood/releases) (`blood.exe` on `PATH` or `$env:BLOOD_HOME`)
- LLVM / Clang 16+ (`winget install LLVM.LLVM`)
- Visual Studio 2022 C++ Build Tools + Windows 10/11 SDK

### Build & Test
```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

This runs `blood check`, `blood lint`, `blood test`, compiles `blood_screensaver.exe`, and produces the GUI-subsystem `BloodDrip.scr`.

See [CHANGELOG.md](CHANGELOG.md) for what changed in each version.

## License

[MIT](LICENSE) © 2026 Ben Newcomb
