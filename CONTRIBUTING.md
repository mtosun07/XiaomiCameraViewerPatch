# Contributing

Thanks for helping. The most useful contribution is a test report for a camera model.

## Camera reports

Open an issue with the **Camera report** form. Both "works" and "does not work" help. Remove account names, device IDs, tokens, IP addresses and camera pictures before you post anything.

## Settings reports

Open an issue with the **Camera settings report** form if a setting does something else here than in the Mi Home app, or if you would like settings for another model. A comparison of each value helps most, also if all of them are right. In the window **Camera settings**, **Compare...** takes you through it, and **Report...** copies the result for the form.

## Bugs

Open an issue with the **Bug report** form. Include the patch version, your Windows version and the exact error text of the script.

## Pull requests

- Keep each pull request to one change.
- There is one folder for each version of the app. A change belongs in the folder of the version it was tested with.
- Never add Xiaomi files, patched files or parts of them. The repository holds only scripts, documentation and the source code of the add-on module.
- For a new camera model, add its entry to `viewer-1.5.3.2/scripts/camera-profiles.json` and to the lists in `README.md`, and say where its details come from.
- For the settings of a camera model, add its entry to `viewer-1.5.3.2/src/settings/models.json`. A setting is not added there before each of its choices was compared with the Mi Home app, because the public catalogue is not always right. In a report of the window, that is what "compared with Mi Home" means; "set by hand" is not enough. Take the setting out of `untested.json` in the same change, and say in the pull request what you compared.
- `viewer-1.5.3.2/src/settings/untested.json` is made from the catalogue. It is not corrected by hand.
- For a change to the EXE, document the address, the old and new bytes and the reason in `viewer-1.5.3.2/docs/TECHNICAL.md`, and update the hashes in all three scripts.
- For a change to the add-on module, run `viewer-1.5.3.2\tests\Run-Tests.ps1` and add a test. See [viewer-1.5.3.2/docs/TECHNICAL.md](viewer-1.5.3.2/docs/TECHNICAL.md#building). Texts of its windows need an entry in both files in `viewer-1.5.3.2/src/lang`.
- Requests to the internet are made in `net.cpp` only, and addresses stand in `settings/update.json` only. `check-source.ps1` looks for others.
- `updates.txt` is signed. Leave it as it is, also its line ends.
- Run `Build-Patch.ps1` before you submit, and check that it finishes without errors.
