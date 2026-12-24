# Security policy

## Supported versions

Only the latest release is supported. It applies to Xiaomi Camera Viewer 1.5.3.2.

## Reporting a problem

If you find a security problem in the scripts or the add-on module of this repository, for example a way they could damage a system or leak data, please report it privately through [GitHub's private vulnerability reporting](https://github.com/mtosun07/XiaomiCameraViewerPatch/security/advisories/new). Do not open a public issue for it.

Please include the steps to reproduce it and the version you used. You should get a first answer within a week.

Problems in Xiaomi Camera Viewer itself, in its libraries or in Xiaomi's services are out of scope. Report those to Xiaomi.

## What the add-on module can reach

- It has no network code of its own. Requests for camera settings go through the app's own function to the Xiaomi cloud, and to no other address.
- It only reads and writes settings that are listed in `viewer-1.5.3.2/src/settings/models.json`, with the values listed there. A setting is only written when you change it in the window for the settings, or have changed it there before while the camera was offline. It has no path for actions, such as formatting the SD card. Besides that, **Open all cameras** and **Record all** press the button **Continue** of the app for a camera that the app has paused, and the app then sends this camera the command to turn on.
- What a camera sends is checked before it is saved. A recording can have up to 128 MB, or 32 MB if the camera does not say its size, and take up to 15 minutes. Only MP4 files whose parts are complete are saved, except for damaged ones that you ask for.
- The preview opens files with the FFmpeg libraries of the app. It uses only their reader for MP4 and their decoders for HEVC and H.264, whatever a file contains. This does not cover the parsers of FFmpeg: it may still use the one for the format of the sound.
- It does not read the account, the password or the tokens, except for the account name that the title bar shows: it is read there to shorten it in a narrow window, and neither stored nor sent. The module runs in the process of the app, so Windows would not prevent it; the tests check that its source code has no other reference to them.
- Changes that wait for a camera are kept in `%APPDATA%\XiaomiCameraViewerPatch\settings.ini`. A program that runs under your Windows account could write there too, and so have a camera turned off, for example. What is not allowed for the model is ignored. The app shows changes that wait in the window for the settings, and tells you when one is applied.

## Good practice

- Build the patched files yourself with `Build-Patch.ps1`. Never run a patched EXE that someone else sends you.
- Take `libmiss.rec` only from the releases of this repository, or build it yourself with `Build-Addon.ps1`. Compare its SHA-256 hash with the one on the release page.
- The scripts check the SHA-256 hash of the EXE before they change anything. If a check fails, do not work around it.
- The install script cannot know the hash of `libmiss.rec`. It shows the hash and asks you before it installs the module.
