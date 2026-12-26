# Changelog

Notable changes to Blood Screensaver. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and versions follow [Semantic Versioning](https://semver.org/).

## [0.2.1] - 2026-12-26

### Added

- **Pool** setting (slider and `--pool N`, 40-100%, default 75%): how much of the screen blood may cover before old trails drain away. 100% never drains.
- This changelog.

### Fixed

- Long runs no longer fill the screen with solid red. Old trails thin out and fade while new drips keep falling.
- Blocky patches inside the bottom pool.

### Changed

- The bottom pool has a wavy surface when full instead of a flat line.
- Thin blood tints the background less, so edges and fading trails blend in smoothly.

## [0.2.0] - 2026-12-26

Merged in [#1](https://github.com/bnewcomb/blood-screensaver/pull/1); not published as a separate release.

### Added

- Settings dialog (`/c`) for amount, speed, thickness and background, saved per user in `HKCU\Software\BloodDrip`.
- `--amount`, `--speed`, `--thickness` and `/live` flags that override saved settings for one run.
- Windows version details and themed dialog controls in `BloodDrip.scr`.

### Fixed

- The Screen Saver Settings preview no longer fills with solid red; it renders larger and scales down to the pane.
- `/p` with a dead window handle exits instead of opening a demo window.

### Changed

- Running with no arguments opens settings instead of the fullscreen saver, as Explorer's **Configure** expects. Use `/s` for fullscreen.
- The preview uses the saved settings, with the wallpaper as its live background.
- Building requires Blood v0.0.24 or later (was v0.0.22).

## [0.1.0] - 2026-12-24

Initial release.

### Added

- Blood simulation and renderer: top curtain, meandering drips, falling drops and a bottom pool, with glossy highlights and refraction.
- Windows `.scr` that drips over the live desktop across all monitors, or over dark glass with `/dark`.
- Standard `/s`, `/p` and `/c` screensaver flags, and an interactive windowed mode (`/w`).
- `--dump-frame` for rendering a frame to BMP without a window.

[0.2.1]: https://github.com/bnewcomb/blood-screensaver/compare/9e1d337...v0.2.1
[0.2.0]: https://github.com/bnewcomb/blood-screensaver/compare/v0.1.0...9e1d337
[0.1.0]: https://github.com/bnewcomb/blood-screensaver/releases/tag/v0.1.0
