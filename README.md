# Xiaomi Camera Viewer: C201 and newer camera patch

Adds cameras that the Windows app **Xiaomi Camera Viewer 1.5.3.2** hides, so that you can watch their live video on a PC.

- **Xiaomi Smart Camera C201** (`xiaomi.camera.c201`): tested and working.
- **Xiaomi Outdoor Camera CW300** (`mxiang.camera.moc006`): [reported to work](#reported-to-work) by a user.
- **35 other models**, such as the C300, C302, C401, C500, CW400 and CW500: **untested**, a potential fix only. [Your feedback is needed](#untested-models).

The official app hides these cameras because their models are missing from the camera list it downloads from Xiaomi. This patch makes the app read a local copy of that list, with the missing models added.

**[Install](#install)** · [Features](#features) · [Untested models](#untested-models) · [Security notes](#security-notes) · [Technical details](viewer-1.5.3.2/docs/TECHNICAL.md) · [Changelog](CHANGELOG.md)

![The window with the recordings of three cameras: days on the left, recordings in the middle, a preview on the right](docs/images/recordings.png)

*Pictures on this page: the add-on with made-up cameras and recordings.*

## Features

| | |
|---|---|
| **[More cameras](#tested-with)** | The C201 and 36 other models appear in the app |
| **[SD card recordings](#sd-card-recordings)** | Download the recordings on your cameras' SD cards, by hand or automatically, and join them into longer videos |
| **[Camera layouts](#camera-layouts)** | More arrangements for the main window, and cameras that you can move with the mouse |
| **[All cameras](#all-cameras)** | Open, close or record the cameras of a room together |
| **[Camera settings](#camera-settings)** | Night vision, recording to the SD card, motion detection and more, also for cameras that are offline at the moment. Those of the 36 other models are untested, and you can compare and correct them |
| **[Updates](#update)** | Tells you when there is a new version of the patch, and downloads and installs it if you want |
| **Turkish** | As a language of the app |
| **Full screen** | Works on every monitor. In the original app it works only on the primary one: on a monitor above or to the left of it, the window jumps to another monitor and does not fill the screen |
| **Title bar** | The window is maximized on the monitor with the mouse pointer, does not move by itself after a double click, can be dragged while it is maximized, follows the mouse while it is resized, at every edge and corner, and opens where it was the last time |

> [!WARNING]
> This is an unofficial modification, **not affiliated with or endorsed by Xiaomi**. You use it at your own risk. Read [Security notes](#security-notes) and [Legal notice](#legal-notice) first.

This repository holds **scripts and the source code of an add-on module**. It contains no Xiaomi software. The scripts build the patched files on your PC from the copy of the app you already have. If you have none yet, see [If you do not have the app yet](#if-you-do-not-have-the-app-yet).

This project began with one camera that the app did not support. The app turned out to have room for much more: SD card downloads, layouts, camera settings, and even a tidier About page. Thanks to Xiaomi for leaving so much to do :)

## Tested with

Xiaomi Camera Viewer 1.5.3.2 on Windows 10 (64-bit).

| Model | Live video | SD card downloads | Import from the card |
|---|---|---|---|
| `xiaomi.camera.c201` | Works | Works | Works |
| `chuangmi.camera.026c02` | Still works | Works | Not tested |
| `chuangmi.camera.ipc019` | Still works | Works | Works |

Smart home devices that are not cameras stay hidden, as before.

Full screen was tested with four monitors: the primary one, one above it, one to its left and one diagonally above left, with different resolutions. Other setups are untested.

## SD card recordings

Click **SD card recordings** in the title bar of the app, or in the user menu.

- **Download** single recordings, a selection or whole days. A double click downloads a recording, or plays it when it is there.
- **Time range:** select the recordings between two times, for example 14:10 to 14:40. In the list of all recordings, you give a date with each time, and everything in between is selected. Either way, the list goes to the first selected recording.
- **Automatic download:** new recordings of a camera that is open are downloaded within about two minutes. With **Open cameras that are not playing**, the others are opened for a moment every 10 minutes to look for new recordings. Or every day at a set time. The app must be running.
- **Join** recordings into one video for each hour, day, month or time slot, into videos of about 60 minutes, or into a single one. The window shows how many videos this makes before you start. Recordings are never split or re-encoded. Once a joined video is ready, the clips that were downloaded only for it are deleted.
- **Join what is already here:** select downloaded recordings and choose where the video goes. It is a copy; the recordings stay, and can be joined again. That also works for recordings that are only in a joined video by now: they are taken out of it without any loss, and the video stays as it is. If that is not possible, they are downloaded again from the SD card for it, and removed afterwards.
- **Import from card:** put the camera's SD card in a card reader and copy the recordings from there. For a full card this is much faster than Wi-Fi. Nothing on the card is changed. It works with cards that have a folder `MIJIA_RECORD_VIDEO`, and with those of the C201, which have files such as `video_0002_0_10_<first>_<last>.mp4` instead.
- **Folders:** one for each day, or one for each camera.
- **Show in folder**, in the menu of the right mouse button, opens Windows Explorer with the recording selected.
- **Save anyway**, in the same menu, is for a recording that failed because it is damaged on the card, for example after a power failure. What the camera has of it is saved, and the file name ends in `-damaged`. Your player may show only a part of it, or nothing. Such a file is marked in the list and is left out of joined videos. This is never done automatically.
- If downloads need your attention while the window is closed, the button in the title bar gets a red frame and a dot. Point at it to see why.
- What you have downloaded stays in the list when the camera is offline or no longer in the app.
- A small preview, without sound. It shows MP4 videos with HEVC or H.264, which is what the tested cameras send. Recordings of another kind can still be downloaded and played in your player if they are MP4 files.

Good to know:

- A camera sends its recordings only while it is connected. The app opens it in the main window for a download and closes it afterwards. A camera that you open yourself, there or with **Connect**, stays open.
- **Delete** moves the downloaded file to the Recycle Bin. The add-on never deletes anything on the SD card, but the camera itself overwrites its oldest recordings when the card is full.
- Speed depends on the camera. In a test, recordings of one minute took between 1 and 31 seconds. A recording that is not complete after 15 minutes counts as failed.
- 100 MB stay free on the drive. Downloads wait before they would need that space, and go on by themselves once there is more.
- If a camera does not answer a request for a recording, its connection is renewed: the add-on stops the camera and plays it again. Otherwise a late answer could be saved as another recording. The video in the main window is away for a few seconds, and if you were watching a recording from the SD card there, it goes back to live. This happens only while something waits for the camera, at most every 30 minutes, and never while the app records the camera. Until then its downloads wait, and the window says so. A camera that you opened stays open.

The recordings are saved to `Xiaomi Camera` in your Videos folder unless you choose another one.

## Camera layouts

The view button of the main window has more choices: all cameras at once, any number of the same size, and ready-made layouts with one or two large cameras. You can also draw your own layouts and save them. To move a camera, drag its title onto another one.

![The editor for layouts, with one large camera and six small ones](docs/images/layout-editor.png)

If the cameras do not fit on one page, the title bar shows the page and lets you turn it.

## All cameras

![The buttons in the title bar, with the menu of All cameras open](docs/images/title-bar.png)

Click **All cameras** in the title bar.

- **Open all cameras** plays the cameras of the selected room, or all of them if **All Rooms** is selected, also those on other pages. Two connect at a time. Cameras that are offline, asleep or waiting for their PIN code are left out. A camera that the app has paused, because nobody used it for a long time, goes on.
- **Close all cameras** stops their live video. The cameras stay on and go on recording to their SD cards. If the app is recording any of them, you are asked first, because the recording ends too.
- **Record all** records each of these cameras in a file of its own, in the folder that the app uses for its recordings. Cameras that are not playing are connected first, and each one begins as soon as its video is there. Those that already record go on.
- **Stop recording** ends the recordings in the selected room, also those that you started yourself. The cameras stay connected.

While cameras are recording, a red dot in the title bar shows how many, in all rooms.

If you close a camera while it is still connecting, it can appear for a moment before it stops.

A note below the button tells how many cameras were connected, closed or recorded, and why others were not.

A camera that you open this way stays connected after downloads from it. One that you close is not opened again for downloads that wait, until you play it or download something from it. Cameras that were not connected when you closed the others can still be opened for downloads.

Every connected camera needs processor time and bandwidth. With many cameras, **Hardware Acceleration** in the settings of the app may help.

## Camera settings

![The window with the cameras on the left and the settings of one of them on the right](docs/images/camera-settings.png)

Click **All cameras** in the title bar and choose **Camera settings**, or choose it in the user menu. The window shows all cameras of your account, whatever room is selected.

- The settings of a camera are read when you choose it. The window shows when that was, and **Read again** reads them once more.
- A change is sent at once. Two seconds after it was accepted, the camera is asked for the setting again, and only then the change counts as applied. Until then this setting cannot be changed again; the others can.
- If the camera is offline, the change waits until it is back, also if you close the app in between. The window shows what waits and which value the camera has, and lets you cancel it. When it is applied, a note below the button **All cameras** tells you.
- If a camera does not accept a change, it is tried again for about half an hour. After that, the window tells the reason, and you can try again or cancel.
- **Apply to all cameras**, in the menu of the right mouse button, gives a setting to the other cameras too. Those that do not have it, or not with this value, are left out and named.
- **Camera on** is the camera itself. While it is off, it neither films nor records to its SD card. That is not the same as **Close all cameras**, which only closes the live video in the app.
- What is shown in grey cannot be changed here, such as the space on the SD card.

The settings of the three models in the table [Tested with](#tested-with) were compared with the Mi Home app, as far as the app has them. Those of the 36 [other models](#untested-models) were not. For any other model the window says that there are no settings.

Some settings may not be in the Mi Home app at all. The window gives you access to them, but there is nothing to compare them with. For some, such as **Motion sensitivity**, it is also hard to tell from the camera whether a value has an effect, or the one that its name says. That a change counts as applied only means that the camera has kept the value. You use such settings at your own risk.

If a setting does something else here than in the Mi Home app, or if you would like settings for another model, please [report it](../../issues/new?template=settings-report.yml).

### Settings of untested models

These settings come from a public catalogue, which is not right for every model. A setting may do something else than its name says, or its choices may be mixed up. The window tells you so, and nothing can be changed before you have pressed **I understand**.

- **A change is a trial.** It is sent once, and only to a camera that is online. The window then shows whether the camera has taken the value and what else has changed. That does not prove that the name is right: look at the picture or at the Mi Home app.
- **Go back to the old value** is there after each trial until you decide, also after a restart of the app. If you change **Camera on**, or if the camera turns itself off after a change, the old value is set again after a minute unless you press **Keep it**. This works only while the app runs and the camera answers.
- **Recording to the SD card**, and settings where the catalogue contradicts itself, cannot be changed until you have compared them. With a wrong value the recording would stop without a word.
- **Compare...** goes through the choices of a setting with you. You change it in the Mi Home app step by step, and the window watches what the camera reports. Nothing is written until the end, when what has changed is set back. If the app ends in the middle, it tells you at the next start if something is still changed. While **Camera on** or the recording is compared, the camera does not film or record for a short time.
- **Corrections:** if the comparison finds another meaning, you can save it. You can also use **Correct by hand...**, without the comparison. A corrected setting is marked, applies to all your cameras of this model, and can be put back with **Back to the original definition**.
- **Apply to all cameras** leaves out settings that nobody has compared.
- **Report...** shows what you have found and copies it, so that you can paste it into the [form](../../issues/new?template=settings-report.yml). It holds the model and the numbers of the settings, but no names, IDs or times. Nothing is sent. Such reports decide which settings count as tested.

For a tested model, the comparison and the correction are in the menu of the right mouse button.

## Untested models

> [!IMPORTANT]
> The author does not own these cameras, so **none of them was tested before it was added**. They are added as a potential solution. A camera may appear in the list and still show no picture, no sound or the wrong pan and tilt direction.

**If you have one of them, please [report your result](../../issues/new?template=camera-report.yml)**, whether it works or not. Reports decide which models move to the tested list and which get fixed or removed.

### Reported to work

Users of this patch have reported these. What is not named here is not known.

| Camera | Model | Works | Report |
|---|---|---|---|
| Xiaomi Outdoor Camera CW300 | `mxiang.camera.moc006` | Live video in every quality, pan and tilt | [#1](https://github.com/mtosun07/XiaomiCameraViewerPatch/issues/1) |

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

## Versions

| Xiaomi Camera Viewer | Patch | Folder |
|---|---|---|
| 1.5.3.2 | [1.4.2](../../releases/tag/viewer-1.5.3.2-v1.4.2) | [`viewer-1.5.3.2`](viewer-1.5.3.2) |

The releases up to 1.3.0 are for Viewer 1.5.3.2, too. Their tags have the form `v1.3.0`.

## Requirements

- Windows with PowerShell 5.1 or later
- Xiaomi Camera Viewer **1.5.3.2**, already installed, signed in and started at least once. If you do not have it, see [below](#if-you-do-not-have-the-app-yet)
- Administrator rights, to install and to restore

The scripts check the SHA-256 hash of the app and stop if it is any other version.

### If you do not have the app yet

Skip this if Xiaomi Camera Viewer 1.5.3.2 is installed already. You do not need to install it again, only the patch.

1. Look for **Xiaomi Camera Viewer** on Xiaomi's official website and download version 1.5.3.2 there. In December 2026 only the site for India had it ([this page](https://www.mi.com/in/product/xiaomi-camera-viewer-app)). The page may move. Another version does not work: the patch changes certain bytes of exactly this one, so the scripts stop with any other.
2. If it is a ZIP, extract it. Open PowerShell in the folder with the installer and check it:

   ```powershell
   Get-FileHash .\XiaomiCameraViewerInstaller.exe
   ```

   The SHA-256 hash of the installer of 1.5.3.2 is

   ```text
   23B39863CC8762CB3F4F61B526A1D0CED0609F87748F62E5C630E53703107B1D
   ```

3. Run the installer, start the app and sign in with your Xiaomi account. Wait until the main window is there, then close the app.
4. Go on with [Install](#install).

The installer is not in this repository or its releases. It belongs to Xiaomi, and passing it on would need Xiaomi's permission. If Xiaomi does not offer it any more and you find it somewhere else, use it only if its hash is the one above: then it is the same file, wherever it comes from.

## Install

1. Download `XiaomiCameraViewerPatch-<version>-viewer-1.5.3.2.zip` from the release in the table [Versions](#versions), and extract it.
2. Open PowerShell in the extracted folder and build the patched files:

   ```powershell
   powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\Build-Patch.ps1
   ```

3. Close Xiaomi Camera Viewer.
4. Open PowerShell **as administrator** in the same folder and install:

   ```powershell
   powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\Install-Patch.ps1
   ```

   It shows the SHA-256 hash of the module and waits. Compare the hash with the one on the release page, and type `y` only if they are the same.

5. Start the app as usual. Windows now shows "Unknown publisher" in the administrator prompt; see [Security notes](#security-notes).

If the app is not in `C:\Program Files (x86)\Xiaomi\Xiaomi Camera Viewer`, add `-AppDir "<folder>"` to each command.

The ZIP has the add-on module in its folder `dist`. You can also [build it yourself](viewer-1.5.3.2/docs/TECHNICAL.md#building) and put yours there.

## Update

The add-on tells you when there is a new version, also one for a newer version of the app. Click **Update** in the title bar, which is there only then, or choose **About the patch and updates** in the menu of your profile picture. That window is always there, and the page **About** in the settings of the app has a link to it. It also shows which patch is installed, its [MIT License](LICENSE), its [User Agreement](viewer-1.5.3.2/TERMS.md) and the address of this page, and looks for a new version when you press **Check now**.

- Before a download you accept the [MIT License](LICENSE) and the [User Agreement](viewer-1.5.3.2/TERMS.md); both open in the window. Nothing is downloaded or installed without you.
- **Download and install** downloads the new add-on, checks it and puts it in the folder of the app. It runs after you have closed the app and opened it again. This is there if nothing but the add-on is new.
- **Only download**, or **Download the update** if more than the add-on is new, saves the whole package in your Downloads folder, checks it and shows where it is. Close the app, extract the ZIP and follow the steps in `INSTALL.txt`, which are the same as under [Install](#install). The window shows the hash that the install script has to show.
- **If the app does not open after an update:** in `C:\Program Files (x86)\Xiaomi\Xiaomi Camera Viewer`, delete `libmiss.rec` and rename `libmiss.rec.old` to `libmiss.rec`. That is the version from before. It stays there until the next update.
- For the version of the app that you have, you do not need to uninstall first. For a newer version of the app, download the patch first, then [uninstall](#uninstall) the old one, update the app from Xiaomi's official source, start it once and install the new patch.
- **Look for new versions** has the choices **At every start**, **Once a day**, **Once a week** and **Off**. **Check now** also works when it is off.
- The first time, a note in the main window tells you about the check. Nothing is requested before you press **OK** there, choose how often, or press **Check now**.

Version 1.3.0 and earlier ones cannot look for updates. You can also look at the [releases](../../releases) yourself. Changes are listed in the [changelog](CHANGELOG.md).

## Uninstall

Close the app, then run this as administrator:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\Restore-Original.ps1
```

This puts the original EXE back, checks its hash and removes the files the patch added.

Your recordings stay where they are, and so do the settings of the add-on. To remove the settings too, delete the folder `%APPDATA%\XiaomiCameraViewerPatch`.

## What changes

- 93 bytes in `Xiaomi Camera Viewer.exe`: 23 for the camera list, 67 for the full screen fix and 3 to load the add-on module. The original is kept beside it as `Xiaomi Camera Viewer.exe.orig`.
- One new file, `c201_profiles.json`: your app's own camera list plus the models in [`viewer-1.5.3.2/scripts/camera-profiles.json`](viewer-1.5.3.2/scripts/camera-profiles.json). Entries Xiaomi already provides are never changed.
- Another new file, `libmiss.rec`: the add-on module with the SD card downloads, the layouts, the button for all cameras, the camera settings, the check for updates and the Turkish texts. It runs inside the app and uses the app's own connection to the cameras and to the Xiaomi cloud. It looks for updates on GitHub itself, see [Security notes](#security-notes).

Addresses, bytes and hashes are in [viewer-1.5.3.2/docs/TECHNICAL.md](viewer-1.5.3.2/docs/TECHNICAL.md).

## Limitations

- **No automatic camera list updates.** The patched app does not download new lists. To refresh yours, restore the original, start and close the app once, then build and install again.
- **App updates remove the patch.** Versions other than 1.5.3.2 are not supported.
- **Only the C201 was tested by the author.** The CW300 was [reported to work](#reported-to-work); all other added models are [untested](#untested-models).
- **Only three models have tested settings.** Those of the others can be wrong, see [Settings of untested models](#settings-of-untested-models).
- **Automatic downloads need the app.** They run only while it is open and signed in.
- **Changes that wait need the app.** A camera gets them only while the app is open and signed in.
- **SD card downloads were tested with three models.** Others may use a different format.
- Xiaomi can change its servers or camera firmware at any time, which may stop the patch from working.

## Security notes

- **The digital signature becomes invalid.** Changing the EXE breaks Xiaomi's signature, so Windows shows "Unknown publisher", and antivirus or application control software may warn about the file or block it.
- **The app runs as administrator**, as the original does. Only run a patched EXE that you built yourself. Do not download one from somebody else.
- **The add-on module runs with the same rights.** Take `libmiss.rec` only from the [releases of this repository](../../releases), where GitHub builds it from the source code, or build it yourself.
- Get the original app only from Xiaomi's official source.
- Read the scripts before you run them. `-ExecutionPolicy Bypass` applies only to that one command and does not change your system settings.
- The scripts make no network connections. The add-on makes connections of its own only for updates: it reads a small file of this repository from GitHub, at every start of the app unless you change that, and downloads a new version when you press **Download and install**, **Only download** or **Download the update**. If the User Agreement of that version is another one, it reads that, too, while the window for updates is open. It connects to `raw.githubusercontent.com` and `github.com`, and to the servers under `githubusercontent.com` that GitHub sends downloads from. Windows may contact others to check their certificates.
- GitHub may collect data under its own [privacy statement](https://docs.github.com/site-policy/privacy-policies/github-general-privacy-statement). Nothing about your account or your cameras is sent. Nothing is sent to the developer of the patch either, who cannot see who uses it, or how. The first request is made only after the app has told you about it, and you can turn the check off.
- The information about new versions is signed, and the add-on only saves a file that matches it. The key is not kept on GitHub. This does not protect your first download from this page.
- For camera settings the add-on hands requests to the app's own function, which sends them to the Xiaomi cloud like the app's other requests.
- The scripts and the add-on do not read or change your Xiaomi account, password or tokens. Only the account name in the title bar is read, to shorten it in a narrow window. It is neither stored nor sent. The app itself still connects to Xiaomi and to your cameras as usual.
- Recordings are saved with the camera's device ID in the names of the files and folders. Rename a recording before you share it.
- The add-on writes to the folder you choose with administrator rights, and follows links in it. Choose a folder that other Windows accounts cannot write to.
- The app's `log.txt` can contain account and device IDs. Remove them before you share a log, for example in an issue.

## Legal notice

This section is general information, not legal advice.

- **No affiliation.** This is an independent project. "Xiaomi", "Mi" and other product names are trademarks of their respective owners and are used here only to identify the products the patch works with.
- **Xiaomi's software stays Xiaomi's.** The license below covers only the contents of this repository. It gives you no rights to Xiaomi Camera Viewer, its libraries or its camera list.
- **Do not share the patched files.** What `Build-Patch.ps1` writes to `dist`, the patched EXE and the original EXE include Xiaomi's copyrighted material. Share this repository instead.
- **Check your own situation.** Modifying or reverse engineering the app may breach Xiaomi's license agreement or terms of service, and the law on this differs between countries. You are responsible for making sure your use is allowed, and for any consequences, including for your Xiaomi account or warranty.
- **Respect privacy.** Use this only with cameras you own or are authorized to access, and follow the surveillance, recording and data protection laws that apply to you.
- **No warranty.** The project is provided "as is". To the extent the law allows, the author is not liable for any damage, data loss, loss of video or security monitoring, or other harm from its use. Do not rely on it for safety-critical monitoring. The [User Agreement](viewer-1.5.3.2/TERMS.md) ([Türkçe](viewer-1.5.3.2/TERMS.tr.md), [中文](viewer-1.5.3.2/TERMS.zh.md)) says this in full.
- **Updates.** By downloading an update in the app you accept the [MIT License](LICENSE) and the [User Agreement](viewer-1.5.3.2/TERMS.md).

Rights holders with a concern can open an issue in this repository.

## License

[MIT](LICENSE), copyright (c) 2026 Mustafa Tosun. You may use, modify and redistribute the contents of this repository, also commercially, as long as you keep the copyright and license notice.

The add-on module uses the Qt 5 and FFmpeg libraries that come with the app. This repository and its releases do not include them.
