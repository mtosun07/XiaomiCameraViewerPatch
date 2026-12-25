# Security policy

## Supported versions

For each version of Xiaomi Camera Viewer in the table [Versions](README.md#versions), only the latest release of the patch is supported. At present that is Viewer 1.5.3.2.

## Reporting a problem

If you find a security problem in the scripts or the add-on module of this repository, for example a way they could damage a system or leak data, please report it privately through [GitHub's private vulnerability reporting](https://github.com/mtosun07/XiaomiCameraViewerPatch/security/advisories/new). Do not open a public issue for it.

Please include the steps to reproduce it and the version you used. You should get a first answer within a week.

Problems in Xiaomi Camera Viewer itself, in its libraries or in Xiaomi's services are out of scope. Report those to Xiaomi.

## What the add-on module can reach

- It has network code of its own only for updates (`viewer-1.5.3.2/src/net.cpp`). It uses the HTTPS functions of Windows, connects to `raw.githubusercontent.com` and `github.com`, and follows redirects only for a download and only to `github.com` and `githubusercontent.com`. The addresses are part of the module and cannot be changed in `settings.ini`. A certificate that Windows does not accept ends the connection.
- It sends the name `XiaomiCameraViewerPatch`, without a version, and the path of the file. The path of a download and of its User Agreement has the versions of the app and of the patch that is requested. It sends no cookies and does not sign in anywhere, also not with the Windows account.
- The file with the version information has a signature, which is checked before anything else in it is read. The keys for it are part of the module. A new version is only offered if its number is higher, and it is only saved if its size and SHA-256 hash are the signed ones. Until then it is only in memory. The module does not extract the package and does not run anything in it.
- **Download and install** replaces the module itself, `libmiss.rec`, and nothing else. The app runs as administrator, so Windows does not ask again. The new module has to have the signed SHA-256 hash, and it is never in a folder that other programs can write to, if the app is under `C:\Program Files (x86)`. The signed information is read again just before that, and the EXE has to be the one that the new version is for. The file is replaced when you press the button, and Windows loads it at the next start of the app. Whoever has the key for the signature and access to the repository could offer a harmful module in this way, but not install it without your click.
- The User Agreement that you accept is the one in the module if its hash is the signed one. Otherwise it is read from GitHub and compared with the signed hash, and the download stays locked until it matches.
- If you only download the package, it is in your Downloads folder, with the mark that Windows gives to files from the internet. A program that runs under your Windows account could change it there before you install it, as with any download. If the app runs with another Windows account than the desktop, because the password of an administrator was typed in, you are asked for a folder instead.
- Requests for camera settings go through the app's own function to the Xiaomi cloud.
- It only reads and writes settings that are listed for the model in `viewer-1.5.3.2/src/settings/models.json` and `viewer-1.5.3.2/src/settings/untested.json`, with the values listed there. The second file comes from a public catalogue and was not compared with real cameras; the window says so. Your own corrections can give these settings and values another meaning, but cannot add any.
- A setting is only written when you change it in the window for the settings, or have changed it there before while the camera was offline. For an untested setting nothing waits for a camera that is offline and nothing is tried again; one that you have compared with the Mi Home app waits only while the app runs. Before the first change the module stores the value that the camera had, so that you can go back to it. If you do not confirm a change of **Camera on** within a minute, or the camera turns off after a change, it writes that value back, as long as the app runs and the camera answers. After a comparison with the Mi Home app it writes back what has changed.
- It has no path for actions, such as formatting the SD card. Besides that, **Open all cameras** and **Record all** press the button **Continue** of the app for a camera that the app has paused, and the app then sends this camera the command to turn on.
- What a camera sends is checked before it is saved. A recording can have up to 128 MB, or 32 MB if the camera does not say its size, and take up to 15 minutes. Only MP4 files whose parts are complete are saved, except for damaged ones that you ask for.
- The preview opens files with the FFmpeg libraries of the app. It uses only their reader for MP4 and their decoders for HEVC and H.264, whatever a file contains. This does not cover the parsers of FFmpeg: it may still use the one for the format of the sound.
- It does not read the account, the password or the tokens, except for the account name that the title bar shows: it is read there to shorten it in a narrow window, and neither stored nor sent. The module runs in the process of the app, so Windows would not prevent it; the tests check that its source code has no other reference to them.
- Changes that wait for a camera are kept in `%APPDATA%\XiaomiCameraViewerPatch\settings.ini`. A program that runs under your Windows account could write there too, and so have a camera turned off, for example. What is not allowed for the model is ignored. The app shows changes that wait in the window for the settings, and tells you when one is applied. For a setting that is untested, or that you have corrected, changes that stand in the file are ignored.
- Such a program could also change your corrections there, so that a word such as **Always** stands for another value of the camera, or mark a setting as compared. The window and the messages mark every corrected setting. It could turn off the check for updates or delay its message, but not give it another address or key.
- The report about the settings is only copied to the clipboard, after you have seen it. It holds the model, the version of the patch and the numbers of the settings, but no names, IDs or times. The only values in it are numbers of choices that the module does not know. Nothing is sent.

## Good practice

- Leave the check for updates on, or watch the releases of this repository, so that you hear of security fixes.
- Build the patched files yourself with `Build-Patch.ps1`. Never run a patched EXE that someone else sends you.
- Take `libmiss.rec` only from the releases of this repository, or build it yourself with `Build-Addon.ps1`. Compare its SHA-256 hash with the one on the release page.
- The scripts check the SHA-256 hash of the EXE before they change anything. If a check fails, do not work around it.
- The install script cannot know the hash of `libmiss.rec`. It shows the hash and asks you before it installs the module.
