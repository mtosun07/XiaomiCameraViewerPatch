# Changelog

All notable changes to this project are listed here. Versions follow [Semantic Versioning](https://semver.org/). Every version applies to Xiaomi Camera Viewer 1.5.3.2 only.

## [1.2.0] - Unreleased

### Added

- An add-on module, `libmiss.rec`, with these features:
  - Downloads of recordings from the cameras' SD cards: single ones, a selection or all, by hand, as soon as they are recorded, or every day at a set time.
  - Joined videos for each hour, day, month or time slot, of about 60 minutes, or of the whole selection.
  - Joined videos of recordings that are already downloaded, saved where you choose.
  - Import of recordings from an SD card in a card reader.
  - A folder for each day or one for each camera.
  - Camera layouts: any number of cameras of the same size, ready-made and own layouts, and moving cameras with the mouse.
  - Turkish as a language of the app.
- `Build-Addon.ps1`, which builds the module from source, and tests for it.

### Fixed

- A double click on the title bar could maximize the window on another monitor, and move a restored window a little.
- A maximized window could not be dragged by its title bar.

### Changed

- The install script needs `libmiss.rec` in `dist` besides the files of `Build-Patch.ps1`. The release page has it. The script shows the hash of the module and asks before it installs it.
- The scripts put each file in place only after a checked copy, so an interrupted installation can be repeated.
- The install script replaces the patches 1.0.0 and 1.1.0 directly, and the restore script accepts all versions.

## [1.1.0] - 2026-12-19

### Fixed

- Full screen on monitors other than the primary one. On a monitor above or to the left of the primary monitor, the full screen button moved the window to another monitor and did not fill the screen. Leaving full screen then moved a maximized window to the primary monitor. Both now stay on the window's own monitor. Details are in [docs/TECHNICAL.md](docs/TECHNICAL.md#full-screen-on-other-monitors).

### Changed

- The install script now replaces patch 1.0.0 directly, and the restore script accepts both versions.

## [1.0.0] - 2026-12-12

### Added

- Support for the Xiaomi Smart Camera C201 (`xiaomi.camera.c201`).
- Profiles for 36 more camera models, untested.
- Camera report form for issues.

[1.2.0]: https://github.com/mtosun07/XiaomiCameraViewerPatch/compare/v1.1.0...v1.2.0
[1.1.0]: https://github.com/mtosun07/XiaomiCameraViewerPatch/compare/v1.0.0...v1.1.0
[1.0.0]: https://github.com/mtosun07/XiaomiCameraViewerPatch/releases/tag/v1.0.0
