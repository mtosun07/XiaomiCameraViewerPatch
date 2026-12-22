# Technical details

These details apply to Xiaomi Camera Viewer 1.5.3.2, a 32-bit C++/Qt 5 program. Addresses are virtual addresses with image base `0x400000`.

## Why cameras are hidden

At each start the app requests a camera profile list (`pc_supported_cameras`) from `https://api.io.mi.com/app/service/getappconfig` and saves it as `device_profile.dll`, which is a JSON file despite its name. It skips any device whose model has no profile and logs:

```text
ignore model: xiaomi.camera.c201
```

The list examined had 41 entries and no C201. Adding the C201 to `device_profile.dll` by hand does not last, because the next start overwrites the file.

| Address | Role |
|---|---|
| `0x4CEE1D` | Looks up a profile for every device on the account and skips devices without one |
| `0x4CEF7E` | Writes `ignore model: %s` |
| `0x4E6380` | Finds a profile by exact model name. Only names containing `chuangmi.camera`, `mijia.camera` or `isa.camera.hlc7` fall back to a built-in default |
| `0x4E7740` | Downloads the profile list |
| `0x4E8120` | Loads the list. Reads the local file only if the download fails |

## EXE changes

| File offset | Address | Before | After | Effect |
|---|---|---|---|---|
| `0xE755C` | `0x4E815C` | `E8 DF F5 FF FF` (`call 0x4E7740`) | `33 C0 90 90 90` (`xor eax, eax` and three `nop`) | The download counts as failed, so the app reads the local file |
| `0x8167C4` | `0xC177C4` | `device_profile.dll` | `c201_profiles.json` | The app reads the patch's own file and leaves the stock file alone |

The second change replaces a string of the same length (18 characters).

The full screen fix adds the changes listed under [Full screen on other monitors](#full-screen-on-other-monitors). No other byte changes.

## Full screen on other monitors

The app has no real full screen mode for its main window. The tile's full screen button calls `0x45FFD0`, which resizes the frameless main window to cover the monitor it is on, and back.

| Address | Role |
|---|---|
| `0x45FFD0` | Turns full screen on or off for the main window (`this->parent()`) |
| `0x460030` | On: saves the geometry, gets `screenGeometry(screenNumber(window))` and applies it |
| `0x460082` | Off: restores the saved geometry. A maximized window is then moved to `(0, 0)` |

Two lines are wrong for any monitor whose top edge is not at 0, or whose left edge is not at 0:

- **On:** the rectangle's top edge is set with `QRect::setY(-1)`. The intent is to start one pixel above the monitor, but `-1` is an absolute coordinate. On a monitor above the primary one, for example from y = -1440 to -1, the window becomes one pixel high at y = -1 and Windows places it on the monitor below.
- **Off:** `setGeometry(0, 0, width, height)` puts a maximized window on the primary monitor.

The fix:

| File offset | Address | Before | After |
|---|---|---|---|
| `0x5F455` | `0x460055` | `push -1`, `lea ecx, [ebp-30h]`, `call QRect::setY` | `dec dword ptr [ebp-2Ch]` (`y1` of the rectangle) and 8 `nop` |
| `0x5F4A3` | `0x4600A3` | `setGeometry(0, 0, geometry().width(), geometry().height())` | `setGeometry(QApplication::desktop()->availableGeometry(pos()))`, the same call the app's own maximize button uses |

So the top edge is now one pixel above the window's own monitor, and leaving full screen maximizes the window on the monitor it came from. On the primary monitor nothing changes.

The EXE is built with ASLR (`/DYNAMICBASE`), so Windows can load it at another address and then corrects every absolute address listed in the `.reloc` section. The relocation entries of the changed code are adjusted to match:

| File offset | Page | Before | After |
|---|---|---|---|
| `0x874732` | `0x460000` | `0x305C` | `0x0000` (the `setY` call is gone) |
| `0x87473C` | `0x460000` | `0x30A8`, `0x30B0`, `0x30BA`, `0x30C2`, `0x30D0` | `0x30AE`, `0x30BB`, `0x30C3`, `0x30CD`, `0x0000` |

An entry of `0x0000` has type `IMAGE_REL_BASED_ABSOLUTE`, which Windows skips.

## Camera profiles

[`scripts/camera-profiles.json`](../scripts/camera-profiles.json) holds the added entries. The build script appends those that are missing from the app's own list and leaves existing entries alone. The app puts no limit on the number of entries.

| Field | Value | Reason |
|---|---|---|
| `miss_version`, `full_encrypt` | `0` | As in the stock entries of recent cameras. Always use the newer "miss" connection |
| `video_encoding.codec` | `1` | H.265, as in those entries |
| `audio_encoding.sampleRate` | `16000` (`8000` for `isa.camera.hlc6`) | As in the stock entries of `chuangmi.camera.026c02` and `isa.camera.hlc7` |
| `ptz_direction` | `1` or `0` | `0` turns the pan and tilt controls off. Set from each model's public MIoT specification |

The C201 entry is confirmed: the app connects and starts live video through its existing `libmiss.dll`, which is not modified. All other entries copy the same pattern and are untested.

Only exact model names are added, so the filter keeps working for every other device.

### How the untested models were chosen

A model is included if it meets all of these conditions:

1. It is missing from the app's list and has no built-in default (see `0x4E6380` above).
2. It is marked as released in the public MIoT catalogue and has a public Xiaomi or Mi product name.
3. Its MIoT specification shows no battery or mobile network (4G) features.
4. It is not a doorbell, and it is not known to need the older TUTK connection.

The "more likely" group has also been reported to stream H.265 over a CS2 connection in other open source software. The app's `libmiss.dll` supports CS2 too, which is how it reaches the newer cameras.

### Video quality

The app's quality menu sends these `videoquality` values:

| Menu | Value |
|---|---|
| Auto (default) | `2` |
| SD | `1` |
| HD | `3` |

According to measurements by other projects, `isa.camera.hlc8a` sends no video for `2`, while `isa.camera.500dh` and `mxiang.camera.moc006` send a low resolution. All three send full resolution for `3`, so **HD** is the setting to try first.

### Sources

- [go2rtc: known Xiaomi cameras](https://github.com/AlexxIT/go2rtc/blob/master/internal/xiaomi/DEVICES.md) and its [user reports](https://github.com/AlexxIT/go2rtc/issues/1982)
- [xiaomi-camera-viewer](https://github.com/lubos-hnanicek/xiaomi-camera-viewer): quality measurements for the CW300, CW400 and CW500
- [MIoT specification catalogue](https://home.miot-spec.com/): model IDs, names and features

## Startup check

At startup the app looks for unexpected `.exe` and `.dll` files in its folder. The patch does not change this check. The check does not verify the hash or signature of the main EXE, but an extra `.exe` file would trigger a warning. That is why the backup ends in `.orig`.

The app also compares the MD5 of the files it ships with against a table in the EXE. The table starts at `0xC60E00` and has 487 entries of 24 bytes: pointers to the relative path, the file name and the MD5 string, then three more values. The MD5 of the main EXE is empty in this table, which is why the patched EXE passes. Other files in the table, such as `libmiss.dll`, cannot be replaced without a warning.

## SHA-256 hashes

| File | SHA-256 |
|---|---|
| Original `Xiaomi Camera Viewer.exe` | `8C994A93ECE35CF21DE95B22964FC64C8C579E126F7719404FC6D894D4375442` |
| Patched `Xiaomi Camera Viewer.exe`, patch 1.1.0 | `8244475792F46B241AFE9AF31458DDD66EC5BEB0126C80A2A95EACA6529B98AE` |
| Patched `Xiaomi Camera Viewer.exe`, patch 1.0.0 | `04B4A9256B61D49194A3A70086264452F2E9DB1DDB3B7701BEDD35468AFDA75E` |

The install script accepts the 1.0.0 file and replaces it. The restore script accepts both.
