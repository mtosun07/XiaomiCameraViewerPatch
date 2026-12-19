# Changelog

All notable changes to this project are listed here. Versions follow [Semantic Versioning](https://semver.org/). Every version applies to Xiaomi Camera Viewer 1.5.3.2 only.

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

[1.1.0]: https://github.com/mtosun07/XiaomiCameraViewerPatch/compare/v1.0.0...v1.1.0
[1.0.0]: https://github.com/mtosun07/XiaomiCameraViewerPatch/releases/tag/v1.0.0
