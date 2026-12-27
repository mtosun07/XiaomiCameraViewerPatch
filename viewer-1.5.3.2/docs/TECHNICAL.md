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

The full screen fix adds the changes listed under [Full screen on other monitors](#full-screen-on-other-monitors), and the add-on module needs the one under [Add-on module](#add-on-module). No other byte changes.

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

## Add-on module

SD card downloads, the camera layouts, the button for all cameras, the camera settings, the check for updates and the Turkish texts are in a module of their own, `libmiss.rec`, a 32-bit DLL built from [`src`](../src). The EXE loads it in place of `libmiss.dll`, Xiaomi's connection library:

| File offset | Address | Before | After | Effect |
|---|---|---|---|---|
| `0x849D9A` | `0xC4AD9A` | `libmiss.dll` | `libmiss.rec` | The name in the import table. Three bytes differ, from `0x849DA2` |

- `libmiss.dll` stays in place, unchanged, and the module loads it. The [startup check](#startup-check) compares its MD5, so replacing it would cause a warning.
- The module's name does not end in `.dll`, because the same check looks for unexpected `.dll` files.
- The string has the same length and holds no address, so the `.reloc` section does not change.

### Functions

The EXE imports six functions of `libmiss.dll` by number. The module exports the same numbers:

| Number | Function | In the module |
|---|---|---|
| 75 | `invoke_miss_rpc_process` | Passed on |
| 79 | `miss_client_session_close` | Ends the downloads of the session first, and keeps the rest of a file from the app until the session is closed |
| 80 | `miss_client_session_open` | Notes the camera's ID, model and name |
| 82 | `miss_cmd_send` | Passed on |
| 85 | `miss_rdt_send` | Puts the app's requests in line with the module's own |
| 93 | `register_miss_client_callback` | Replaces the callbacks for the file channel and for a lost connection, and passes on what is not the module's |

The camera's name is not among the arguments of number 80. It is read from the caller's object at `0x4C381B`, and only if the ID there is the expected one.

### File channel

The app asks for the list of recordings over the file channel (RDT). The module uses the same channel to ask for files. All numbers are 32-bit little-endian.

| Message | Content |
|---|---|
| Request | command, length of the data, data |
| Command 6 | The list. The reply has a header of 12 bytes and 8 bytes for each recording: start (Unix time), then length in seconds and flags |
| Command 1 | One file. Data: start as in the list, 0, 0 |
| Reply to command 1 | 1, size of the file, four zero bytes, then the MP4 file |

The channel carries one request at a time. The module waits until the app's own request is answered, and keeps the replies to its own requests from the app.

When the main window is minimized or a camera cell is on another page or room, the app skips its frame handler (`0x4C679F`) unless live recording is on, so its 90-second list refresh (`0x4C7704`) never runs. Once the last whole list on a connected session is 100 seconds old, the module sends the 4-byte command 6 request itself. It uses the same queue as the app's requests, never cuts into a running file transfer, and does not run while the app's own request is active or waiting. Replies to the module's own list requests are kept from the app, including while a session is closing.

That goes on while a session is being closed. A camera cannot be told to stop sending a file, and `libmiss.dll` hands over what arrives until it has closed the session. The app only has a reader for lists (`0x4C8330`). It would take the second word of a part of a video for the length of a list, and it does not check whether it got the memory for that: it writes to address 0 at `0x4C83E6`. The thread of `libmiss.dll` ends with that, and the app waits for it forever without a window. A list that the app has asked for still goes to it.

A reply is only saved if as much came as it says, and if it is a video whose parts (the boxes of the MP4 file) are all complete. What can go wrong:

| Reply | Result |
|---|---|
| Fewer bytes than its size says, or a part of the video is not complete and the size is 0 | The transfer was interrupted. Tried again, three times in all |
| As many bytes as its size says, but the last part of the video is not complete | The recording is damaged on the card. Tried again, three times in all |
| Not a video | Not tried again |
| Larger than allowed | Not tried again |
| Not complete after 15 minutes | Failed. An automatic download tries it again after 30 minutes, as after other failures |
| None | See [No answer](#no-answer) |

The size of a file may be 128 MB. The memory for it is reserved once, when the reply begins. If the camera gives 0 as the size, the memory grows with what comes, up to 32 MB. The slowest camera examined needs 31 seconds for a recording of 6.6 MB, so the 15 minutes are only reached if something is wrong. The camera cannot be told to stop, so after them the rest is received and thrown away, and the module requests nothing else before it has ended. The app's own requests for the list go on.

Before a recording is requested, the module checks that 100 MB stay free on the drive. It counts with the size from an earlier try, or that of the largest file of this camera so far, or 16 MB if there was none yet, and adds what is still coming from the other cameras. If there is not enough space, nothing is requested and nothing fails: the queue waits as for a full disk, looks every few seconds, and goes on by itself once there is enough. The result of the check is used for 30 seconds. Previews are not part of this, because they go to the temporary folder.

If the folder is changed while a recording is coming, it is saved in the new one. If it is being written at that moment, the file stays in the old folder and the recording is requested again for the new one. If it was complete already, it stays in the old folder and is not shown as downloaded in the new one.

#### No answer

A reply does not say which recording it is. So a reply that comes very late could be taken for that of the next request, and be saved under a wrong name.

1. A request has 20 seconds to be answered, and then another 60 in which nothing else is requested. If the reply comes in that time, it is thrown away and the queue goes on.
2. After that, no file is requested on this connection any more (`stuck` in `src/download.h`). The app's own requests go on. Two things end this: the late reply, which is thrown away, or a new connection, on which it can no longer come.
3. If something waits for the camera, the module makes the new connection: it presses Stop Play and, once the camera is in state 2, Play. For each camera it does so at most every 30 minutes, only in state 10, not while Stop Play is off because of a recording, and not within 10 seconds after a click on the camera.
4. The recording that was not answered is requested again, three times in all, but after the others that wait. Otherwise it could stop them again and again. A preview keeps its place.

A camera that the user opened is not closed after the last download, as before. If it does not connect again, Play is pressed again after 5 minutes, or 2 minutes after the last look if it was offline or asleep, until it is connected, or the user clicks on it or closes it.

#### Damaged recordings

A recording that failed because it is damaged on the card can be saved with **Save anyway**. It is requested once more, and this request has a mark in the queue (`keep` in `src/download.h`). Only for such a request the second row of the table does not count: what came is written as it is. The other two rows still apply, so an interrupted transfer is never saved.

- The name gets `-damaged` at its end: `2026-12-05_07-00-00+0300-<ID>-damaged.mp4`. If the camera sends all of the recording this time, it gets its ordinary name and is a recording like any other.
- The file is recognized by its name, in every folder of the camera. The window lists it as **Saved, but damaged**.
- It never goes into a joined video and is not counted when the window says what comes of a selection. A video of several recordings that waits for it is made without it.
- Automatic downloads do not request the recording again, and never save a damaged one by themselves. The import from a card takes it for one that is here already.
- If there is a whole file of the same recording too, that one counts.

### Windows of the app

The module runs inside the app's process and uses the Qt files that the app ships with. It starts with `qAddPreRoutine` when the app creates its `QApplication`, and finds the app's menus, buttons and camera cells by their Qt class and object names.

To open a camera for a download, it presses the app's own Play and Stop Play buttons in the main window. There are no connections to cameras besides the app's.

- A camera that was opened for a download is closed 60 seconds after the last one, or 25 seconds after connecting if nothing was downloaded. A camera that the user opened stays open, also if that was done with **Connect** in the window of the recordings.
- With **Open cameras that are not playing** and **As soon as recorded**, disconnected cameras are opened every 10 minutes to check for new recordings (every 2 minutes if offline or asleep, every 5 minutes while downloads wait). With **Every day at**, the same applies once the set time has passed until that day's list has been checked. The recordings window shows the next check time and a **Check now** button for the selected camera while such a check is pending.
- In the states 1 (reads the properties) and 8 (disconnects) the app does not take a Play. The button is pressed as soon as the camera is in state 2 or 4.
- A camera has 90 seconds to connect. The app asks for the list of recordings right after the connection and then about every 90 seconds while the cell is visible (otherwise the module asks after 100 seconds), and the module can ask for files only after such a list. So if the video is there, but no list, it waits up to 180 seconds.
- **Connect** is not shown while the video of the camera is there, and cannot be pressed while the camera is on its way (states 6, 7 and 9). Until the list comes, the window says that it waits for it.

For the layouts, five functions of the main window are redirected in memory. The file on disk is not changed for this. If the first bytes of any function are not the expected ones, or the memory of any of them cannot be made writable, none is redirected: the layouts stay off and the rest works.

| Address | Role |
|---|---|
| `0x45FF00` | Number of cameras on a page |
| `0x460450` | Places the cameras of a page |
| `0x45C830` | Applies a view |
| `0x45C770` | A view was chosen in the menu |
| `0x45C8C0` | Turns the page |
| `0x4900D0` | Called: marks the chosen entry of the view button |
| `0x45FC30` | Called: fills the page |

### All cameras

The menu **All cameras** works on the list of the selected room, which the main window keeps at `+84h`. If the functions above are not the expected ones, the button is not shown, because the room is not known then.

The module only presses the app's own buttons, `play_btn_`, `stop_play_btn_`, `record_btn_on_`, `record_btn_off_` and `continue_btn`. The state of a camera is a number in the content of its cell (`+24h`, then `+2Ch`), which `0x40E3E0` sets. **Record all** connects the cameras in the same way as **Open all cameras**:

| State | Meaning | Open all cameras | Close all cameras |
|---|---|---|---|
| 1 | Reads the properties | Waits | Waits |
| 2 | Stopped | Play | Nothing to do |
| 3 | Asleep | Left out | Nothing to do |
| 4 | Failed | Play, once | Nothing to do |
| 5 | Wants the PIN code | Left out | Nothing to do |
| 6 | Signs in | Waits | Waits |
| 7, 9 | Connects, waits for the video | Waits | Stop Play |
| 8 | Disconnects | Waits, then Play | Waits |
| 10 | Plays | Counts as connected | Stop Play |
| 11 | Offline | Left out | Nothing to do |
| 13 | Paused by the app after a long time without the user | Continue, then Play | Nothing to do |
| 14 | Not supported | Left out | Nothing to do |

- Play (`0x406FF0`) sets state 1 or 6 and Stop Play (`0x407E00`) state 8 before they return. After an error the app tries again up to ten times by itself, and sets state 4 only when it gives up (`0x4073F0`). So a camera that is in state 4 or 2 after Play has not connected.
- In state 13 the button `continue_btn` is pressed, once for each command of the user, and never by itself, not even during a recording. Its handler (`0x4081E0`, `MiCameraClient::wakeUp` at `0x4A01E0`) is the one of the button for a camera that is asleep, too: it sends the camera `set_power` with `on`. If the cloud accepts that, the state is 1, 2, 5 or 6 before the handler returns, and in state 2 the module presses Play. If not, it stays 13, and the camera counts as paused after 20 seconds. A camera in state 3 may have been turned off on purpose, so it is left out.
- That handler waits for the cloud in an event loop of its own, up to 10 seconds. So the module presses `continue_btn` from the event loop and not from its own timer, and for one camera after the other.
- At most two cameras are on their way at a time, because each one makes a request to the cloud and a handshake. A camera has 90 seconds to connect and 75 to stop. There is no limit for the number of connected cameras.
- The app can lose a stop. Stop Play only leaves a message for the thread of the camera, and the function that connects (`0x4A1AA0`) never looks for one. While that function waits for an answer of the cloud, it runs an event loop of its own (`0x4D2383`). A stop that arrives then finds no connection to end, the cell shows state 2, and the camera connects all the same. That is certain for states 1 and 6, so Stop Play is not pressed in these. It is possible at the beginning of state 7.
- That is why a camera is watched for 90 seconds after it was stopped. If it goes on to state 7, 9 or 10, Stop Play is pressed again, at most six times. The watch ends when the user clicks on the camera or has it connected in another way. The same is done for a camera that was opened for a download and did not connect in time.
- A camera records if `record_btn_off_` is not hidden. Stop Play is disabled during a recording, so the recording is ended first (`0x4159B0`) and Stop Play is pressed half a second later. The app counts its recordings in the handlers of these buttons, which is why they are never bypassed.
- The handler of `record_btn_on_` (`0x4157D0`) does not check whether the camera plays or records already. So the button is only pressed in state 10, once, and only if `record_btn_off_` is hidden.
- The handler does nothing but show a message while the frame "Buffering" is visible. That frame is `status_info_frame`, at `+C8h` in the content of the cell; `loading_widget_` is another one, for the states 1 and 6 to 9. The app shows it as soon as the video has started (`0x4072CD`) and hides it a second after the first pictures, but only if it is visible (`0x40F06B`). In a cell that is not on the page it is not visible, so it is never hidden there, and the app records all the same. That is why the module asks `isVisible()`, as the app does, and not `isHidden()`.
- A camera that plays has 60 seconds until it can record. It does not count as one of the two that are on their way.
- **Stop recording** presses `record_btn_off_` and nothing else. A camera that still connects for **Record all** then stays connected and does not record.

The number of recordings in the title bar is that of all cells whose `record_btn_off_` is not hidden, in every room. It is counted again when the app shows or hides one of these buttons, and every two seconds, because cells can also go away.

For downloads, a camera that was connected this way counts as opened by the user and is not closed after the last download. One that was stopped this way counts as stopped by the user and is not opened again for the queue. A camera that was not connected at that moment is not affected.

### Camera settings

The module can read and change the settings of a camera through the Xiaomi cloud. The window for it is described [below](#window-for-the-settings).

It sends nothing itself. It calls three functions of the app, in the same way as the app does at `0x4C85C0` for every connection to a camera:

| Address | Role | First bytes |
|---|---|---|
| `0x506370` | `operator new`, for the 8 bytes of a `MiotApi` | `55 8B EC EB 0D FF 75 08` |
| `0x4AAFD0` | `MiotApi::MiotApi(QObject *parent)` | `55 8B EC 51 89 4D FC` |
| `0x4ABB30` | `MiotApi::sendV2Request(unused, const QString &path, const QString &json, QJsonObject *answer)`, 0 if there is an answer | `55 8B EC 6A FF` |

- The bytes are compared before every request. If any of them is different, nothing is sent any more and the rest of the module works.
- The app signs and encrypts the request and chooses the server. The module gives it a path and a JSON text and gets the JSON answer. It does not read the account, the password or the tokens. Requests and answers are not written to a file as they are; the last values that were read and the changes that wait are kept in `settings.ini`, see [Files](#files). `tests\check-source.ps1` looks for the addresses and names of that data in `src`.
- There are two paths, `/miotspec/prop/get` and `/miotspec/prop/set`. Actions, such as formatting the card, have a path of their own, which the module does not contain.
- The app turns the JSON text into bytes with the code page of Windows, so it must be ASCII.
- `sendV2Request` waits in an event loop of its own, up to 10 seconds. The app calls it on the threads of its cameras, and the module on one thread for all requests, never on that of the windows. In the event loop a second request would begin inside the first one, so the next one is only handed over after the answer.
- When the app closes, a request on its way is waited for, up to 10 seconds. The thread is not ended by force, and its event loops are not ended early.

[`src/settings/models.json`](../src/settings/models.json) says which settings a model has, with the numbers of service and property and the values that are allowed. It is part of the module. The numbers come from the public [MIoT catalogue](https://home.miot-spec.com/). They differ even for the same setting:

| Model | Night vision | Recording to the card |
|---|---|---|
| `chuangmi.camera.ipc019` | 0 automatic, 1 off, 2 on | 1 never, 2 when something moves, 3 always |
| `chuangmi.camera.026c02` | 0 on, 1 off, 2 automatic | 0 always, 1 when something moves, 2 never |
| `xiaomi.camera.c201` | 0 off, 1 on, 2 automatic | 0 never, 1 when something moves, 2 always |

The catalogue is not right everywhere. For `chuangmi.camera.ipc019` it says that 2 is always and 3 is when something moves (property 2.7). The camera does the opposite: a change in the Mi Home app arrives here with the numbers of the table, and the other way round. The module cannot notice such a mistake, because it writes and reads with the same table. Only a comparison with the Mi Home app shows it, so a setting needs one before it is added to this file, see [CONTRIBUTING.md](../../CONTRIBUTING.md#pull-requests). Settings that were not compared are in [another file](#untested-settings).

A setting that the Mi Home app does not have cannot be compared this way. An example is `motion_sensitivity` (property 5.3) of `chuangmi.camera.026c02` and `xiaomi.camera.c201`: the camera takes and returns the values, but their meaning is only known from the catalogue, and their effect was not measured.

So the module uses words such as `always` everywhere but in the requests. For a model that is in neither file nothing is sent, and a setting that is marked `read_only` or a value that is not listed is never written.

A change of a setting that was compared goes like this:

1. It is noted in `settings.ini` and sent at once if the camera is online. If not, it waits without a limit, until the camera is back or the change is cancelled. A later change of the same setting takes its place.
2. Two seconds after the cloud has accepted it, the setting is read again, and once more after another 3 and 5 seconds if the camera still has another value. The change is only done if the camera has the new value.
3. If that fails, it is tried again after 30 seconds, 5 minutes and 30 minutes, and also when the app starts or the camera comes back. After the fourth failure it stays as failed.

A camera is offline if its cell has state 11. In the states 0 and 1 the app does not know yet, so nothing is sent either. For a camera that is offline the cloud answers with code 0 and the last values it knows for some properties, and with `-704042011` for the others. So values that arrive in state 11 are not taken as read. The code `-704042011` does not count as a failed try; if the app shows the camera as online all the same, the next request is made after five minutes.

#### Window for the settings

The window looks at the state of the cells once a second, and at the changes five times a second, so a camera that goes offline or comes back is shown without opening it again. The settings are read when a camera is chosen, when the window is opened and when the camera comes back, and once by itself after a comparison that ended with the app (see below).

- For each setting there is the value that the camera had when it was last read, and the change that the user wants, if there is one. A change waits, is on its way, or was not applied. While a change exists, the control shows the wanted value and the line below it the known one with its time.
- While a change is on its way, its control is locked, so that the next one begins only after the result of the last one is known. The other settings stay free. The control is free again if the camera goes offline or if there is no result after 30 seconds. A change that is made then takes the place of the last one.
- The time in the head of the window is that of most settings. A setting that was read at another time shows its own.
- A value that was never read is left empty. No default is shown in its place.
- A number or a time is passed on 1.2 seconds after the last click on an arrow, or when what was typed is complete. The mouse wheel never changes a setting; it moves the page.
- A change that was applied is told in the window. If the window is not in front, it is told below the button **All cameras**, as soon as that place is free, and stays in the window until it has been open once.
- **Apply to all cameras** passes the value on as a word, not as a number, so it means the same for every model. It uses the same checks as a single change.
- The space on the card is given in units of 1024 bytes. The catalogue does not name the unit. For `chuangmi.camera.026c02` it fits the size of the card, and for `xiaomi.camera.c201` it follows from the largest value that is allowed. The status of the card of the C201 is a number without a description, so it is shown as a number.

The text that the cloud sends with an error is not shown. These codes have a text of their own in the three languages, and every other one a general text. The number is always shown.

| Code | Meaning |
|---|---|
| `-704030023`, `-4002` | The property cannot be written |
| `-704220043`, `-4005` | The value is wrong |
| `-704053036`, `-704083036` | The camera did not answer in time |
| `-704053100` | Not possible in the current state of the camera |
| `-704030992` | Too many requests |
| `-704042011` | The camera is offline |

If the functions of the app are not the expected ones, the menus do not have the entry.

#### Untested settings

[`src/settings/untested.json`](../src/settings/untested.json) has the settings of the 36 other models. It was made from the MIoT catalogue as it was on 2026-12-24, and nothing in it was compared with a camera. The two files are separate so that a setting cannot count as tested by mistake. A model can be in both: if `models.json` has the name or the property of a setting, that one is used.

| Field | Meaning |
|---|---|
| `id`, `type`, `values`, `range`, `read_only` | As in `models.json` |
| `doubt` | The catalogue contradicts itself, so the meaning of the numbers is not known |
| `other` | Numbers of the catalogue without a known meaning. They are shown as numbers and are never a choice |

Names, words and fields that the module does not know make the model invalid, and only this one.

| | Tested | Untested | Compared by the user | `doubt`, and recording to the card |
|---|---|---|---|---|
| Change | Yes | Once the current value was read | Yes | Not before the comparison |
| Waits for a camera that is offline | Yes, in `settings.ini` | No | While the app runs | – |
| Tried again after a failure | Yes | No | While the app runs | – |
| **Apply to all cameras** | Yes | No, neither from it nor to it | Yes | – |

A change of an untested setting is a trial:

1. All settings of the camera are read. The value that it has is written to `settings.ini` as the camera calls it, not as a word, and the file is read again to see that it is there. If not, nothing is sent. A value that is there already, from an earlier trial, is never replaced.
2. The change is sent once.
3. All settings are read after 2, 3 and 5 seconds, all three times, because something else can change later. The window names what has changed with it.
4. The old value stays until the camera has it again or the user presses **Keep it**. If the app ends before that, the next start tells it, and nothing is written by itself.

After a change of **Camera on**, the old value is written again after 60 seconds unless the user keeps the new one. The same happens if the camera turns itself off within 60 seconds after a trial, whatever the name of the setting. This is only done for a trial of the running app, never for one that was read from the file.

#### Comparison with the Mi Home app

The module cannot see a wrong meaning by itself, because it writes and reads with the same table. In a comparison the Mi Home app writes, and the module only reads ([`src/compare.h`](../src/compare.h)).

- It does not begin while a change that was sent before can still arrive at the camera, because that would look like one of the comparison and be taken back at its end. The window waits up to 15 seconds for it.
- The user sets each choice in the Mi Home app. A value counts when two readings, at least 3 seconds apart, are the same. A step without a change proves nothing, so it is asked again at the end. If the first step shows no change, the camera is read once more after 10 seconds.
- A choice that turns something off is not the last one, except for a switch that was off at the beginning.
- If another property has changed instead, the two may have each other's name. If several have changed, or two choices gave the same value, no definition counts as compared.
- At the end every property that has changed is set back in one request and read again. Then the user is asked what the Mi Home app shows. The answer has to fit what was found; this finds a table that is shifted by one step because a value arrived late.
- The values from before are in `settings.ini` until then. If the app ends in the middle, the camera is read at the next start, 10 seconds after it is in the list or once it is online, and the user is told if something is still changed. Without an answer it is read again after 30 seconds, after 5 minutes and then every 30 minutes. Nothing is written by itself.
- Only if all of this fits, the setting counts as compared. A correction that was made by hand never does.

A correction belongs to a property of a model. It can give it another name of the same type, another order of its words, or none. It cannot add a property or a number. It is one line in `settings.ini`, with the definition that it was made for:

```ini
[correction]
xiaomi.camera.c302n\2.11=card_recording never=0 motion=1 always=2 / untested card_recording always=0 motion=1 never=2 / compared
```

A line that cannot be used, one that gives two settings the same name, and one that was made for another definition lock the setting. The definition of the module is not used again without a word, because the user has found it to be wrong.

### Title bar

The app draws its title bar itself. Its class has the same code twice, at `0x4873D0` for the main window and at `0x448510`:

| Address | Role | Problem |
|---|---|---|
| `0x487620` | Maximizes on `availableGeometry(pos())` | That is the screen of the window's top left corner, even if it is only one pixel over the edge |
| `0x4873D0` | Double click. Ends in `QWidget::mouseDoubleClickEvent`, which calls `mousePressEvent` | After restoring, the window follows the mouse until the button is released |
| `0x487420` | Mouse button pressed | Does not begin to drag a maximized window |

The module handles these mouse events before the app does, and presses the app's own buttons, `max_btn_` and `restore_btn_`. Nothing is changed in the EXE for this.

While the window is resized, the app moves only a frame and changes the window at the end, because its constructor calls `FramelessHelper::setRubberBandOnResize(true)` of `IMIWidgets.dll` (`0x45A1E2`). The module calls the same function with `false`, so that the window follows the mouse.

The app shows the resize pointer at every edge, but at the top the title bar takes the mouse and moves the window, and at the bottom right the magnifier takes it. In these places, 6 pixels wide, the module resizes the window itself.

The size and the place of the window are kept in `settings.ini` (`window/place`, `window/maximized`) and used at the next start, unless its title bar would not be on any monitor. If the window is maximized on a monitor other than the one with the saved rectangle, the saved rectangle is moved onto the monitor the window is on (clamped to fit if smaller) so the next start maximizes there, while keeping the original normal rectangle in memory for the current session. Pending changes are written on close or exit, except while the window is minimized or in full screen.

The account name, `user_name_`, has a fixed width of 100 pixels (`0x45DD8F`), and the window can be as narrow as 660. With the buttons of the module beside it, the name would be drawn below them. So the module makes the name narrower when there is not enough room, and gives it its width back later. If that is not enough, the buttons **Update**, **All cameras** and **SD card recordings** keep only their pictures, all three together, and the tooltip has the name. The pictures are drawn in [`src/icons.h`](../src/icons.h).

The picture of the account is an `MLabel`. When the pointer enters it, the app opens the user menu (`0x45C970`). When the pointer leaves it, the app closes the menu after 200 ms and calls `activateWindow` for the main window (`0x45CB30`). So a pointer that only came along there put the windows of the module behind the main window. While the main window is not the active one, the module keeps both events from the picture. A click on it opens the menu.

The zoom button of the bar at the bottom, `QPushButtonZoom`, had the same effect. Its tooltip is an `IMIToolTip`, a window that belongs to the main window (`0x45E73E`), and the app shows it when the pointer enters the button (`0x487830`). Windows brings the main window to the front together with such a window. The module keeps these events from the button in the same way. Its own notices also belong to the main window. After showing one, the module puts the main window back behind the window that was above it.

### Trouble mark

Every two seconds the module checks whether downloads need the user, and marks the button **SD card recordings** in the title bar with a red frame and a red dot on its picture. The tooltip has a line for each reason.

| Reason | Until |
|---|---|
| The disk is full or the folder is away, and something is in the queue | The queue goes on |
| The folder cannot be made | It can, which is tried every 60 seconds, or another one is chosen |
| A download has failed for good | It is tried again, the recording is here, or the user has seen it in the window |
| A joined video was not written | It is written, or the user has seen it in the window |
| A camera needs its PIN code or did not connect, and something waits for it | It is connected |

This applies to all downloads in the queue, not only to automatic ones. A camera that is offline or asleep is no reason. Something counts as seen when the window is open and active.

### Updates

[`updates.txt`](../../updates.txt) in the main folder of the repository says which patch is the latest for each version of the app. The module reads it 15 seconds after the main window is there, or once a day or a week.

| Part | Content |
|---|---|
| Lines before the empty line, up to four | `signature`, the algorithm (`ecdsa-p256-sha256`), the number of the key, the signature in Base64 (r and s, 32 bytes each). One that is right is enough |
| After the empty line | The signed text, JSON: `product`, `format` (1), `date`, and for each version of the app `viewer`, `patch`, `size` and `sha256` of the package, `module` (the hash of `libmiss.rec`), and, if they are given, `direct` (see below), `terms` (the hashes of the user agreement) and `notes` (what is new), both in three languages |

The signature covers every byte after the empty line, and nothing of the text is read before it is checked. If anything in the text is not as it has to be, all of it is not used. Only a wrong `direct` leaves the rest as it is.

[`src/settings/update.json`](../src/settings/update.json) is part of the module:

| Field | Content |
|---|---|
| `info` | The address of `updates.txt` |
| `project`, `releases` | The page of the project and that of the releases. They are only shown, and not beside a warning that something there may have been changed |
| `tag`, `package`, `download` | How the address of a package is put together from the two version numbers |
| `redirects` | The hosts that a package may come from |
| `terms` | The addresses of the user agreement, by language |
| `keys` | The public keys |

So `updates.txt` can name neither another address nor another file. `tests\check-source.ps1` checks that addresses stand only in `update.json`, that only `net.cpp` makes requests, and that there is no exception for certificates.

| Limit | Version information, user agreement | Package |
|---|---|---|
| Size | 64 KB | 16 MB, and exactly `size` |
| Time | 30 seconds | 5 minutes |
| Redirects | None | 3, to `github.com` and `githubusercontent.com` |

The module uses WinHTTP, on a thread of its own, for one request at a time. The package is kept in memory until its size and hash are checked, and only then written.

| Result of a check | What the window shows |
|---|---|
| No connection, or the status 404, 429 or 5xx | The reason and the page of the releases. Tried again once after 30 minutes, as after a certificate that is not right |
| No signature that is right | That it could not be verified, without an address: whoever has changed the file may have changed the page, too. What was offered before is taken back |
| Another `format` | That this patch is too old to read it, and the page of the releases |
| Older than what was seen before | That. A date that is more than a day ahead in `settings.ini` does not count |

A patch with the same or a lower number is never offered. For a later version of the app, the one with the highest number is offered.

- **First start:** a note in the main window tells about the check. No request is made by itself before it is answered. **OK**, **Check now**, and closing the window after a choice under **Look for new versions** are answers.
- **About the patch:** the same window, **About the patch and updates** in the user menu, always has the license and the user agreement of the installed patch and the address of the project. They come from the module, without a request. The page **About** in the settings of the app (`0x467690`) gets a line that leads there. The app shows a picture of 71 x 63 pixels enlarged to 160 x 160 there, so the module shows it in its own size, puts the links closer together and gives the buttons a larger text. The texts, the links and what the buttons do are not changed, and no picture is added. The widgets have no names, so the module compares the rows of the layout, and changes nothing if they are different. The app waits for its settings in a loop of `IMIChildWindow2::showDialog`, which only the button `QPushButtonClose` of that window ends. So the link presses this button. After `close()` the loop would go on, and the app would crash when it ends (`0x464C14`).
- **Button and message:** the button **Update** is in the title bar as long as there is a later version. The message below it comes once for each version, for 8 seconds.
- **User agreement:** `TERMS.md`, `TERMS.tr.md` and `TERMS.zh.md` are in the folder of the version, in the package and in the module. If the signed hash is that of the text in the module, that one is shown. Otherwise the text is read from the tag of the new version while the window is open, and has to have that hash. Before that, the box cannot be ticked. The box is empty each time the window opens, and also after the version, its file or its agreement has changed.
- **Place:** `Downloads\XiaomiCameraViewerPatch-<version>-viewer-<version>\`, with the ZIP in it. A file that is there with the same content is left as it is. If it has another content, the folder gets a number, such as ` (2)`. The file gets the mark of the internet zone (`Zone.Identifier`).
- **Another Windows account:** if the app runs with another account than the desktop, its Downloads folder cannot be opened there, so the user chooses a folder.

#### Download and install

The patched EXE and the camera list seldom change. If only `libmiss.rec` is new, the module can replace itself, because Windows lets a module that is loaded be renamed ([`src/install.h`](../src/install.h)). The entry then has `direct`:

| Field | Content |
|---|---|
| `from` | The earliest patch for which only the module changes |
| `size` | The size of `libmiss.rec`. Its hash is `module` |
| `exe` | The SHA-256 hash of the patched EXE |

A field that this version does not know may be a condition, so `direct` with one is not used, and neither is one with a wrong value. The package can still be downloaded. The names and their meaning cannot change any more once a release reads them.

The button is there if the entry is for this version of the app, the running patch is not older than `from`, the EXE has the hash, and `libmiss.rec` is beside the EXE, without a link in its place.

1. `updates.txt` is read again. The same entry has to be there, or the version was withdrawn.
2. `libmiss.rec` is read from the release of the tag, with the limits of a package, and its hash is compared in memory.
3. `libmiss.rec.old` of an earlier update is deleted. If that is not possible, the app still runs with it, and has to be started again first.
4. `libmiss.rec.new` is written, and read again to compare it.
5. `ReplaceFileW` gives the running module the name `libmiss.rec.old` and the new one its place. It is tried five times in a second if another program has one of the files open. If it stops half way, the old module gets its name back.
6. The new file is read once more, also up to five times. If it has another content, it is deleted and the old one gets its name back. If it can neither be opened nor deleted, it counts as installed, because it was compared under its other name just before, and it is compared as soon as it can be opened.

A mutex allows one installation at a time. Until the app ends, the module looks every two seconds whether its file is still there, and puts the old one back if a virus scanner has taken the new one away. It does the same for a file with another content that could not be deleted at once. The app does not start without a `libmiss.rec`, so this and a new version that does not run cannot be repaired from inside. For that, the window tells what to do with `libmiss.rec.old` before the app is closed, and this file stays until the next update. `installed` in `settings.ini` is only for the message at the next start.

#### A new version

`tools\Write-UpdateInfo.ps1` writes and signs the file. It makes no network connections. The order for a new version:

1. The tag is pushed, and GitHub builds a draft release.
2. The package and the module are downloaded from the draft. Their build records are checked against the commit of the tag on the maintainer's own computer (`gh attestation verify` with `--source-digest`), and the files in the package are compared with that commit.
3. The release is published.
4. `updates.txt` is written from the same package, signed and pushed. Earlier it would offer a file that is not there yet. With `-From` and `-Module` it gets `direct`: the script compares the EXE, the camera list and the files that are installed in the tags of all releases since that patch, and the published `libmiss.rec` with the one in the package.

The entries for other versions of the app stay in the file and are signed again. If the file has a signature, it has to be right. If it has none, the script takes them too and names them in a warning: they have to be compared by hand then. Before it signs, it shows every field.

A version is withdrawn with a new `updates.txt` that names the one before it.

### Files

| Place | Content |
|---|---|
| `%APPDATA%\XiaomiCameraViewerPatch` | `settings.ini` (see below), `queue.txt` (waiting downloads, a line for each: camera ID, start, length, 1 if it goes first or 0, and then 1 only if it is saved although it is damaged), `joins.txt` (videos to be joined) |
| `Downloads\XiaomiCameraViewerPatch-<version>-viewer-<version>` | A downloaded update |
| `libmiss.rec.old` in the folder of the app | The module from before the last update that was installed from the window |
| `%TEMP%\XiaomiCameraViewerPatch-<random>` | Previews, at most 1 GB, deleted when the app closes or starts the next time |
| `%TEMP%\XiaomiCameraViewerPatch-*.tmp` | Parts of the index while videos are joined |
| `joined.txt` in a camera's folder | Which recordings are in which joined video. Videos that you save elsewhere yourself are not in it. Without it, these recordings count as not downloaded. Only names of `.mp4` files in the same folder are accepted |
| `*.part`, `*.import`, `joining-*.part` and `*.copy` in a camera's folder | Files that are not complete yet |
| `DevicesSort.txt` in the app's folder | The app's own file with the order of the cameras, written when a camera is moved. It is written under another name first and then replaced, so it is never incomplete |

No setting is taken from `C:\ProgramData`, where Qt also looks for them by default and every account of Windows can write.

Groups of `settings.ini` for the camera settings and the updates:

| Group | Content |
|---|---|
| `camera`, by camera ID | `known` and `read`: the last known value and its time. `wanted` and `tries`: a change that waits. `before`: the value before a trial or a comparison. A tested setting is stored with its name and a word. All others are stored with the number of the property and the value of the camera (`2.11=0`), so that a later correction does not change what the entry means |
| `correction`, by model | The corrections, a line for each property |
| `understood`, by model | The user has read that the settings of this model are untested |
| `update` | `check` (`start`, `daily`, `weekly` or `off`; any other word counts as `off`), `asked` (the first note was answered), `last` (the last check), `date` (of the newest information so far), `told` (the versions that the message has shown), `installed` (a patch that was put in place, until the next start has told so) |

The app runs as administrator, but the temporary folder and usually the folder of the recordings can be written to without these rights. The preview folder has a random name, and links in its place are not followed. In the folder of the recordings links are followed, because some people keep their videos on another drive that way.

For a preview, the module uses the FFmpeg libraries that the app ships with. FFmpeg would choose the reader and the decoder by the content of the file. Here the file must begin with the box `ftyp`, only the reader for MP4 is used, and only the decoders `hevc` and `h264`, also while FFmpeg looks for the properties of the sound (`format_whitelist` and `codec_whitelist`). For another format the preview says that it does not show it.

Videos and folders are opened through the Windows Explorer of the desktop, so that the player does not run as administrator. **Show in folder** starts `explorer.exe /select,"<path>"` in the same way, for videos in the folder of the recordings only. If that is not possible, or the path is longer than Explorer accepts (259 characters), they are not opened and the window shows where they are.

The folder of a camera is `Name [model ID]` and is found by the ID, so a new name does not matter. A recording is named after its start in local time with the UTC offset, then the camera ID: `2026-12-05_07-00-00+0300-<ID>.mp4`. One that was saved although it is damaged has `-damaged` behind the ID, see [Damaged recordings](#damaged-recordings).

### Time range

A recording is in the range if any part of it is: one that is still running at the beginning belongs to it, one that begins exactly at the end does not. On a single day, an end before the beginning means a range over midnight. In the list of all recordings, the range goes from one date and time to another; if one date is moved past the other, the other follows. The times are those of the clock on the wall, also on the days when it is changed: an hour that comes twice counts both times. If the length of a recording is not known, only its start counts.

### Joined videos

A joined video is a normal MP4 file with one index. At its end is a box of the type `uuid`, which players skip. It says where each recording is, so that a recording can be taken out again exactly as it was. All numbers are 32-bit big-endian.

| Content | Size |
|---|---|
| ID of the box: `9d3e510c7a264b8fa164e2175bc038d4` | 16 bytes |
| Version (1), number of recordings | 8 bytes |
| For each recording: start (Unix time), size of its samples; then for the video and for the sound: number of samples, number of samples of silence added behind them, original length of the last sample | 32 bytes |

A video that another program has changed usually loses this box. Its recordings are then downloaded again when they are to be joined, if the camera still has them, and removed afterwards.

### SD cards

The cards of two models were examined.

On that of `chuangmi.camera.ipc019`, the recordings are in `MIJIA_RECORD_VIDEO\2026120507\00M00S_<Unix time>.mp4`. They have the same start and size as in the list and in a download.

On that of `xiaomi.camera.c201`, there are files of 128 MB in the main folder, `video_<number>_0_10_<first>_<last>.mp4`, which are filled one after the other. Each has a head (`ftyp`, `free`, `moov`), an index of a fixed size, and then, for each recording, this box and its fragments (`moof`, `mdat`). Behind the last recording is what was there before. All numbers are 32-bit little-endian.

| Offset | Content |
|---|---|
| 0 | 56, big-endian, and `uuid` |
| 8 | `mike_index` and six zero bytes |
| 28 | Start (Unix time) |
| 32 | Length in seconds and flags, as in the list of the camera |
| 36 | Place of this box in the file |
| 40 | Size of the recording with this box |

The import takes the head, the box and the fragments. The camera counts fragments (`mfhd`) and time (`tfdt`) through the whole file, so both begin anew in the copy. The result is the same, byte for byte, as a download of the recording. The place in the box must be the real one, which tells recordings from older remains.

A file with more than 10,000 recordings is left out and counts as a video of another kind. A file of the camera has a few hundred at most. If there is not enough memory to read the card, the window says so and nothing is copied. A recording that there is not enough memory for is left out, and the window gives the reason after the others were copied.

### Building

`Build-Addon.ps1` needs Visual Studio with the C++ tools and the package "qtbase" of Qt 5.12.10 for MSVC 2017 32-bit:

```text
https://download.qt.io/online/qtsdkrepository/windows_x86/desktop/qt5_51210/qt.qt5.51210.win32_msvc2017/5.12.10-0-202011040843qtbase-Windows-Windows_10-MSVC2017-Windows-Windows_10-X86.7z
SHA-256 262bb66304079b9fd6692a273b750b3a74b95a5576fca5e3fa7274e3561594a0
```

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\Build-Addon.ps1 -QtDir "<folder>\5.12.10\msvc2017"
```

The result is `dist\libmiss.rec`. The same source code gives the same file in every folder, because the script compiles a copy with fixed names for all folders. The builds of the compiler and of the Windows SDK have to be the same too, and another one gives another hash. The script shows them, and `-Toolset` and `-WindowsSdk` choose one of several that are installed. The install script has no fixed hash for the module, so that you can install your own build. It checks that the file is a 32-bit DLL, compares it with `libmiss.rec.sha256` if that is in `dist` too, shows its hash and asks before it changes anything.

The versions of the app and of the patch are in [`src/version.h`](../src/version.h). A tag has both: `viewer-<version of the app>-v<version of the patch>`. For a tag of this form GitHub compares them with that file, builds and tests the module and puts it into a draft release, together with a ZIP of what is needed for the installation: `INSTALL.txt`, `LICENSE`, the user agreement in three languages, the module and its hash in `dist`, and from `scripts` the files `Build-Patch.ps1`, `Install-Patch.ps1`, `Restore-Original.ps1` and `camera-profiles.json`. The tags up to `v1.3.0` are older than this form, and their releases have no such ZIP. The summary of the workflow shows the build of the compiler.

GitHub also records where the files were built. To check that with the GitHub command line tool:

```powershell
gh attestation verify libmiss.rec --repo mtosun07/XiaomiCameraViewerPatch
```

`tests\Run-Tests.ps1` builds the module and runs the tests with a simulated camera, and with stand-ins for the libraries of the app. It needs PowerShell 7 and the same `-QtDir`, but neither the app nor a camera. No test sends anything to the cloud or connects to GitHub. These groups are for the camera settings and the updates:

| Group | Tests |
|---|---|
| `settings`, `panel` | Tested settings, and the window |
| `untested` | Untested settings, trials and corrections |
| `compare` | The comparison with the Mi Home app, and the report |
| `net` | Requests, with a server on the same computer |
| `update` | The signature, the text, the times, the download, the installation and the agreement, with a key of the test |
| `update_window` | The window, also for an installation, the first note, the button and the message |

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
| Patched `Xiaomi Camera Viewer.exe`, patches 1.2.0 to 1.4.2 | `94A15B486D1BB434BAFF5B6A55841733BBDC421E597D5EC82B178ABD7B5366E7` |
| Patched `Xiaomi Camera Viewer.exe`, patch 1.1.0 | `8244475792F46B241AFE9AF31458DDD66EC5BEB0126C80A2A95EACA6529B98AE` |
| Patched `Xiaomi Camera Viewer.exe`, patch 1.0.0 | `04B4A9256B61D49194A3A70086264452F2E9DB1DDB3B7701BEDD35468AFDA75E` |

The install script accepts the files of earlier patches and replaces them. The restore script accepts all of them.

The hash of `libmiss.rec` is on the page of each release.
