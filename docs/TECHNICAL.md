# Technical details

These details apply to Xiaomi Camera Viewer 1.5.3.2, a 32-bit C++/Qt 5 program. Addresses are virtual addresses with image base `0x400000`.

## Why the C201 is hidden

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

The second change replaces a string of the same length (18 characters). No other byte changes.

## C201 profile

[`scripts/c201-profile.json`](../scripts/c201-profile.json) uses the same values as `chuangmi.camera.026c02`, a model the app already supports. With it, the app connects to the C201 and starts live video through its existing `libmiss.dll`, which is not modified.

Only this exact model name is added, so the filter keeps working for every other device.

## Startup check

At startup the app looks for unexpected `.exe` and `.dll` files in its folder. The patch does not change this check. The check does not verify the hash or signature of the main EXE, but an extra `.exe` file would trigger a warning. That is why the backup ends in `.orig`.

## SHA-256 hashes

| File | SHA-256 |
|---|---|
| Original `Xiaomi Camera Viewer.exe` | `8C994A93ECE35CF21DE95B22964FC64C8C579E126F7719404FC6D894D4375442` |
| Patched `Xiaomi Camera Viewer.exe` | `04B4A9256B61D49194A3A70086264452F2E9DB1DDB3B7701BEDD35468AFDA75E` |
