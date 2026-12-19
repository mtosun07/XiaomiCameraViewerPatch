# Xiaomi Camera Viewer: C201 and newer camera patch

Adds cameras that the Windows app **Xiaomi Camera Viewer 1.5.3.2** hides, so that you can watch their live video on a PC.

- **Xiaomi Smart Camera C201** (`xiaomi.camera.c201`): tested and working.
- **36 other models**, such as the C300, C302, C401, C500, CW300, CW400 and CW500: **untested**, a potential fix only. [Your feedback is needed](#untested-models).

The official app hides these cameras because their models are missing from the camera list it downloads from Xiaomi. This patch makes the app read a local copy of that list, with the missing models added.

It also fixes full screen on PCs with more than one monitor. In the original app, full screen works only on the primary monitor. On a monitor above or to the left of it, the window jumps to another monitor instead and does not fill the screen.

> [!WARNING]
> This is an unofficial modification, **not affiliated with or endorsed by Xiaomi**. You use it at your own risk. Read [Security notes](#security-notes) and [Legal notice](#legal-notice) first.

This repository holds **scripts only**. It contains no Xiaomi software. The scripts build the patched files on your PC from the copy of the app you already have.

## Tested with

Xiaomi Camera Viewer 1.5.3.2 on Windows 10 (64-bit).

| Model | Live video |
|---|---|
| `xiaomi.camera.c201` | Works |
| `chuangmi.camera.026c02` | Still works |
| `chuangmi.camera.ipc019` | Still works |

Smart home devices that are not cameras stay hidden, as before.

Full screen was tested with four monitors: the primary one, one above it, one to its left and one diagonally above left, with different resolutions. Other setups are untested.

## Untested models

> [!IMPORTANT]
> The author does not own these cameras, so **none of them has been tested with this patch**. They are added as a potential solution. A camera may appear in the list and still show no picture, no sound or the wrong pan and tilt direction.

**If you have one of them, please [report your result](../../issues/new?template=camera-report.yml)**, whether it works or not. Reports decide which models move to the tested list and which get fixed or removed.

### More likely to work

Users of other open source software have reported live video from these models over the same kind of connection this app uses.

| Camera | Model |
|---|---|
| Mi Home Security Camera 1080p | `isa.camera.hlc6` |
| Xiaomi Outdoor Camera CW400 (China) | `isa.camera.hlc8` |
| Xiaomi Outdoor Camera CW400 | `isa.camera.hlc8a` |
| Xiaomi Outdoor Camera AW200 | `isa.camera.hlc9a` |
| Xiaomi Outdoor Camera CW500 (China) | `isa.camera.cw500` |
| Xiaomi Outdoor Camera CW500 Dual | `isa.camera.500dh` |
| Xiaomi Outdoor Camera CW500 Dual (China) | `isa.camera.hlmax` |
| Xiaomi Smart Outdoor Camera 4 Dual (China) | `isa.camera.cw501d` |
| Xiaomi Outdoor Camera CW700S | `isa.camera.700sa` |
| Xiaomi Smart Camera C301 | `mxiang.camera.c301` |
| Xiaomi Smart Camera C500 Dual (China) | `mxiang.camera.c500ch` |
| Xiaomi Outdoor Camera CW300 | `mxiang.camera.moc006` |
| Xiaomi Outdoor Camera AW300 (China) | `mxiang.camera.mod11` |
| Xiaomi Outdoor Camera AW300 | `mxiang.camera.mod13` |
| Xiaomi Smart Camera 3 3K (China) | `xiaomi.camera.069a03` |
| Xiaomi Smart Camera 4 Dual (China) | `xiaomi.camera.082ac1` |
| Xiaomi Smart Camera 4 Zoom (China) | `xiaomi.camera.083ac1` |
| Xiaomi Smart Camera C300 | `xiaomi.camera.c01a01` |
| Xiaomi Smart Camera C302 | `xiaomi.camera.c302n` |

Reports for the C300, C302 and AW200 are mixed: some users got video and others did not.

### Less certain

These are from the same product families, but no public report of working video was found.

| Camera | Model |
|---|---|
| Xiaomi Smart Outdoor Camera 4 4K (China) | `isa.camera.cw501` |
| Xiaomi Outdoor Camera CW700S (China) | `isa.camera.hlzoom` |
| Xiaomi Smart Camera C500 Dual | `mxiang.camera.c500os` |
| Xiaomi Outdoor Camera CW300 (China) | `mxiang.camera.moc001` |
| Xiaomi Smart Camera C401 | `xiaomi.camera.080ao1` |
| Xiaomi Smart Camera C701 Pro | `xiaomi.camera.083ae2` |
| Xiaomi Smart Camera 5 Pro (China) | `xiaomi.camera.090ac1` |
| Xiaomi Smart Camera 4 Pro (China) | `xiaomi.camera.091ac1` |
| Xiaomi Smart Camera 3 (China) | `xiaomi.camera.92ac1` |
| Xiaomi Smart Camera Video Call Edition 2 (China) | `xiaomi.camera.096ac1` |
| Xiaomi Smart Camera PTZ 2K (China) | `xiaomi.camera.c01a02` |
| Xiaomi Smart Camera 4C 3.5K (China) | `xiaomi.camera.c302` |
| Xiaomi Smart Camera C500 | `xiaomi.camera.c302o` |
| Xiaomi Smart Camera C500 Neo | `xiaomi.camera.c500a` |
| Xiaomi Smart Outdoor Camera 4C 3K (China) | `xiaomi.camera.cw301` |
| Xiaomi Smart Outdoor Camera 4 Pro triple-lens (China) | `xiaomi.camera.cw701` |
| Xiaomi Smart Camera 4 Max AI Zoom (China) | `xiaomi.camera.pc02` |

"(China)" marks models sold under a Chinese product name; the English names are translations. Regional versions of one product can have different model IDs, so go by the ID.

### Tips

- **No picture or a blurry one?** Switch the video quality in the app from **Auto** to **HD**. Some of these models, such as the CW300, CW400 and CW500, are known to need it.
- **Two lenses?** The app was not made for dual-lens cameras. Expect to see only one lens.
- **Which model do I have?** With the original app, look in `log.txt` in the app folder for lines such as `ignore model: xiaomi.camera.c201`. Other smart home devices are listed there too.

### Not on these lists?

- Models with `chuangmi.camera` or `mijia.camera` in their ID, such as the C200, C400 and C700, are not affected. The original app already accepts them.
- Battery, 4G and doorbell cameras, and old models that use a different protocol, are left out on purpose.
- For any other camera, open a report with its model ID.

## Requirements

- Windows with PowerShell 5.1 or later
- Xiaomi Camera Viewer **1.5.3.2**, already installed, signed in and started at least once
- Administrator rights, to install and to restore

The scripts check the SHA-256 hash of the app and stop if it is any other version.

## Install

1. Download the source code ZIP of the [latest release](../../releases/latest) and extract it, or clone this repository.
2. Open PowerShell in the repository folder and build the patched files:

   ```powershell
   powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\Build-Patch.ps1
   ```

3. Close Xiaomi Camera Viewer completely, including its system tray icon.
4. Open PowerShell **as administrator** in the same folder and install:

   ```powershell
   powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\Install-Patch.ps1
   ```

5. Start the app as usual. Windows now shows "Unknown publisher" in the administrator prompt; see [Security notes](#security-notes).

If the app is not in `C:\Program Files (x86)\Xiaomi\Xiaomi Camera Viewer`, add `-AppDir "<folder>"` to each command.

## Update

To get newly added models and fixes, download the [latest release](../../releases/latest) and repeat the install steps. You do not need to uninstall first: the install script replaces an earlier version of the patch. Changes are listed in the [changelog](CHANGELOG.md).

## Uninstall

Close the app, then run this as administrator:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\Restore-Original.ps1
```

This puts the original EXE back, checks its hash and removes the files the patch added.

## What changes

- 90 bytes in `Xiaomi Camera Viewer.exe`: 23 for the camera list and 67 for the full screen fix. The original is kept beside it as `Xiaomi Camera Viewer.exe.orig`.
- One new file, `c201_profiles.json`: your app's own camera list plus the models in [`scripts/camera-profiles.json`](scripts/camera-profiles.json). Entries Xiaomi already provides are never changed.

Addresses, bytes and hashes are in [docs/TECHNICAL.md](docs/TECHNICAL.md).

## Limitations

- **No automatic camera list updates.** The patched app does not download new lists. To refresh yours, restore the original, start and close the app once, then build and install again.
- **App updates remove the patch.** Versions other than 1.5.3.2 are not supported.
- **Only the C201 is confirmed.** All other added models are [untested](#untested-models).
- Xiaomi can change its servers or camera firmware at any time, which may stop the patch from working.

## Security notes

- **The digital signature becomes invalid.** Changing the EXE breaks Xiaomi's signature, so Windows shows "Unknown publisher", and antivirus or application control software may warn about the file or block it.
- **The app runs as administrator**, as the original does. Only run a patched EXE that you built yourself. Do not download one from somebody else.
- Get the original app only from Xiaomi's official source.
- Read the scripts before you run them. `-ExecutionPolicy Bypass` applies only to that one command and does not change your system settings.
- The scripts make no network connections and do not read or change your Xiaomi account, password or tokens. The app itself still connects to Xiaomi as usual.
- The app's `log.txt` can contain account and device IDs. Remove them before you share a log, for example in an issue.

## Legal notice

This section is general information, not legal advice.

- **No affiliation.** This is an independent project. "Xiaomi", "Mi" and other product names are trademarks of their respective owners and are used here only to identify the products the patch works with.
- **Xiaomi's software stays Xiaomi's.** The license below covers only the contents of this repository. It gives you no rights to Xiaomi Camera Viewer, its libraries or its camera list.
- **Do not share the patched files.** The contents of `dist`, the patched EXE and the original EXE include Xiaomi's copyrighted material. Share this repository instead.
- **Check your own situation.** Modifying or reverse engineering the app may breach Xiaomi's license agreement or terms of service, and the law on this differs between countries. You are responsible for making sure your use is allowed, and for any consequences, including for your Xiaomi account or warranty.
- **Respect privacy.** Use this only with cameras you own or are authorized to access, and follow the surveillance, recording and data protection laws that apply to you.
- **No warranty.** The project is provided "as is". To the extent the law allows, the author is not liable for any damage, data loss, loss of video or security monitoring, or other harm from its use. Do not rely on it for safety-critical monitoring.

Rights holders with a concern can open an issue in this repository.

## License

[MIT](LICENSE), copyright (c) 2026 Mustafa Tosun. You may use, modify and redistribute the contents of this repository, also commercially, as long as you keep the copyright and license notice.
