# Changelog

All notable changes to this project are listed here. Versions follow [Semantic Versioning](https://semver.org/). Each version of Xiaomi Camera Viewer has version numbers of its own; those below are for Viewer 1.5.3.2.

## [1.4.2] - 2026-12-27

Only the add-on module is new. The patched EXE is the same as in 1.2.0 to 1.4.1.

### Fixed

- Automatic downloads stopped finding new recordings of an open camera while the main window was minimized or the camera was on another page or room, because the app only refreshes the recording list while the camera is visible. The add-on now requests the list itself after 100 seconds without a whole list.
- Camera cards in the recordings window only counted recordings still on the camera's SD card, so their numbers did not match **All recordings** when older downloaded recordings were kept on disk.
- Moving the main window to another monitor while maximized (or maximizing or closing it right after moving) left the old monitor saved, so the next start jumped back to the previous monitor.

### Changed

- With **Open cameras that are not playing** and **As soon as recorded**, disconnected cameras are now checked every 10 minutes instead of every 30 minutes (and in **Every day at**, retries after the set time use the same interval).
- A camera opened automatically is closed after 25 seconds when there is nothing to download, instead of staying open for 60 seconds.

### Added

- The recordings window shows the next check time and a **Check now** button for the selected camera when it is waiting for an automatic check or a retry.

## [1.4.1] - 2026-12-26

Only the add-on module is new. The patched EXE is the same as in 1.2.0 to 1.4.0.

### Fixed

- The app could crash, and stay in memory without a window, when it was closed or a camera was stopped while a recording was being downloaded.
- The windows of the add-on could still disappear behind the main window, when the pointer passed over the zoom button at the bottom right or the add-on showed a notice.
- In the list of recordings, the hour of the time range was selected after a click on **Download**.

### Changed

- The column with the date and time of a recording is now called "Recorded at".

## [1.4.0] - 2026-12-26

Only the add-on module is new. The patched EXE is the same as in 1.2.0 and 1.3.0.

### Added

- The add-on tells you when there is a new version of the patch, also one for a newer version of the app. A button **Update** appears in the title bar, and the window **About the patch and updates** is in the menu of your profile picture.
  - It can download a new version and put it in place, or only download it. Nothing is downloaded or installed without you.
  - It looks for new versions at every start of the app, once a day, once a week or never, as you choose. Before the first time it tells you.
  - The information about new versions is signed, and only a file that matches it is saved.
- Settings for the 36 untested camera models. They come from a public catalogue and can be wrong, so each change is a trial, with a way back to the old value.
- **Compare...** checks a camera setting step by step against the Mi Home app. If the setting turns out to mean something else, you can correct it, also by hand.
- **Report...** in the window for the camera settings copies what you have found for the form on GitHub, without names, IDs or times. Nothing is sent.
- A [User Agreement](viewer-1.5.3.2/TERMS.md) in English, Turkish and Chinese.
- How to get the app and check its installer, in the [README](README.md#if-you-do-not-have-the-app-yet).

### Fixed

- The windows of the add-on went behind the main window when the pointer passed the profile picture.
- The add-on also took settings from `C:\ProgramData`, where every Windows account of the computer can write. It only reads those of your own account now.

### Changed

- A release has one ZIP with everything for the installation. The steps are in its file `INSTALL.txt`.
- The tag of a release names the version of the app, too: `viewer-1.5.3.2-v1.4.0`. The files for Viewer 1.5.3.2 are in a folder of their own.
- The buttons in the title bar have pictures. In a narrow window only the pictures stay.
- The setting **Sensitivity** is called **Motion sensitivity** now.
- The page **About** in the settings of the app says that the app is patched, and names the version of the patch.
- The About page of the app got a little care, too :)

## [1.3.0] - 2026-12-24

Only the add-on module is new. The patched EXE is the same as in 1.2.0.

### Added

- A menu **All cameras** in the title bar, for the cameras of the selected room: open or close all of them, record all of them, and stop the recordings. A number beside it shows how many cameras are recording.
- A window for the camera settings, such as night vision, recording to the SD card and motion detection. Changes for a camera that is offline wait until it is back, and a setting can be applied to all cameras. It has settings for `xiaomi.camera.c201`, `chuangmi.camera.026c02` and `chuangmi.camera.ipc019`.
- For the SD card recordings:
  - Selection by a time range, or from one date and time to another in the list of all recordings.
  - Import from the SD card of the C201.
  - **Show in folder**, which opens Windows Explorer with the recording selected.
  - **Save anyway**, for a recording that is damaged on the card.
  - A mark on the button in the title bar when downloads need your attention, with the reason.
- The window follows the mouse while it is resized, can be resized at every edge and corner, and opens where it was the last time.
- A form for reports on camera settings.

### Fixed

- An answer of the camera that came very late could be saved as another recording. The connection to the camera is now renewed first.
- A camera that was opened with **Connect** was closed a minute after the last download. It now stays open.
- A camera that did not connect in time for a download could connect later and stay open.
- A recording that was complete just before the folder was changed was shown as downloaded in the new folder.
- In a narrow window, the button **SD card recordings** was drawn over the account name.
- The app could crash if it closed its main window while a menu of the add-on or the editor for layouts was open, or if there was not enough memory for an import from a card.

### Changed

- 100 MB stay free on the drive. The space is checked before a recording is requested, and the downloads wait until there is enough.
- A recording that is not complete after 15 minutes counts as failed. If the camera does not say how large a recording is, the limit is 32 MB.
- The preview only opens MP4 videos with HEVC or H.264.

## [1.2.0] - 2026-12-23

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

- Full screen on monitors other than the primary one. On a monitor above or to the left of the primary monitor, the full screen button moved the window to another monitor and did not fill the screen. Leaving full screen then moved a maximized window to the primary monitor. Both now stay on the window's own monitor. Details are in [viewer-1.5.3.2/docs/TECHNICAL.md](viewer-1.5.3.2/docs/TECHNICAL.md#full-screen-on-other-monitors).

### Changed

- The install script now replaces patch 1.0.0 directly, and the restore script accepts both versions.

## [1.0.0] - 2026-12-12

### Added

- Support for the Xiaomi Smart Camera C201 (`xiaomi.camera.c201`).
- Profiles for 36 more camera models, untested.
- Camera report form for issues.

[1.4.2]: https://github.com/mtosun07/XiaomiCameraViewerPatch/compare/viewer-1.5.3.2-v1.4.1...viewer-1.5.3.2-v1.4.2
[1.4.1]: https://github.com/mtosun07/XiaomiCameraViewerPatch/compare/viewer-1.5.3.2-v1.4.0...viewer-1.5.3.2-v1.4.1
[1.4.0]: https://github.com/mtosun07/XiaomiCameraViewerPatch/compare/v1.3.0...viewer-1.5.3.2-v1.4.0
[1.3.0]: https://github.com/mtosun07/XiaomiCameraViewerPatch/compare/v1.2.0...v1.3.0
[1.2.0]: https://github.com/mtosun07/XiaomiCameraViewerPatch/compare/v1.1.0...v1.2.0
[1.1.0]: https://github.com/mtosun07/XiaomiCameraViewerPatch/compare/v1.0.0...v1.1.0
[1.0.0]: https://github.com/mtosun07/XiaomiCameraViewerPatch/releases/tag/v1.0.0
