# Security policy

## Supported versions

Only the latest release is supported. It applies to Xiaomi Camera Viewer 1.5.3.2.

## Reporting a problem

If you find a security problem in the scripts of this repository, for example a way they could damage a system or leak data, please report it privately through [GitHub's private vulnerability reporting](https://github.com/mtosun07/XiaomiCameraViewerPatch/security/advisories/new). Do not open a public issue for it.

Please include the steps to reproduce it and the version you used. You should get a first answer within a week.

Problems in Xiaomi Camera Viewer itself, in its libraries or in Xiaomi's services are out of scope. Report those to Xiaomi.

## Good practice

- Build the patched files yourself with `Build-Patch.ps1`. Never run a patched EXE that someone else sends you.
- The scripts check SHA-256 hashes before they change anything. If a check fails, do not work around it.
