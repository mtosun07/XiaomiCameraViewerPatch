# Xiaomi Camera Viewer: C201 patch

Adds the **Xiaomi Smart Camera C201** (`xiaomi.camera.c201`) to the Windows app **Xiaomi Camera Viewer 1.5.3.2**, including live video.

The official app hides the C201 because the model is missing from the camera list it downloads from Xiaomi. This patch makes the app read a local copy of that list, with the C201 added.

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

Smart home devices that are not cameras stay hidden, as before. Other setups are untested.

## Requirements

- Windows with PowerShell 5.1 or later
- Xiaomi Camera Viewer **1.5.3.2**, already installed, signed in and started at least once
- Administrator rights, to install and to restore

The scripts check the SHA-256 hash of the app and stop if it is any other version.

## Install

1. Download this repository (**Code > Download ZIP**) and extract it, or clone it.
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

## Uninstall

Close the app, then run this as administrator:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\Restore-Original.ps1
```

This puts the original EXE back, checks its hash and removes the files the patch added.

## What changes

- 23 bytes in `Xiaomi Camera Viewer.exe`. The original is kept beside it as `Xiaomi Camera Viewer.exe.orig`.
- One new file, `c201_profiles.json`: your app's own camera list plus the C201.

Addresses, bytes and hashes are in [docs/TECHNICAL.md](docs/TECHNICAL.md).

## Limitations

- **No automatic camera list updates.** The patched app does not download new lists. To refresh yours, restore the original, start and close the app once, then build and install again.
- **App updates remove the patch.** Versions other than 1.5.3.2 are not supported.
- **Only the C201 is added.** Other missing models may use different settings or protocols.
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
