# Contributing

Issues and pull requests are welcome. Please keep changes focused, describe how
you tested them on a board, and match the surrounding style (`tools/quality`
holds the checks).

## Ground rules

- **Never write outside the application slot.** The bootloader, Vibe Mode, its
  settings (`sysmeta`) and the NAND volume belong to the board. Install with
  `mosaico.py iris app-update`; don't erase flash, and never format the NAND
  (`components/mosaico_storage` mounts it read-write without formatting).
- **Keep NVS.** It holds Glimdock and Home pairings and every app's settings.
- **No private values in the tree.** Servers, keys and Wi-Fi credentials come
  from the board's settings (`tools/mosaico-config.py`), never from source.
  Glimdock's private build defaults (`local_credentials.h`) are excluded by
  `GLIMDOCK_PUBLIC_FIRMWARE`.
- **Restart through ESP-Iris** (`esp_iris_mark_planned_restart()` and
  `esp_iris_restart_now()`): it resets the S31's USB so the board comes back on
  USB afterwards.
- **Shutdown handlers must not block**; a blocked restart ends by watchdog and
  leaves USB DMA running into the next boot.
- **Keep the 1 kHz FreeRTOS tick** (`sdkconfig.defaults`). At 100 Hz any wait
  under 10 ms rounds to 0 ticks and spins: the LVGL adapter's "sleep until the
  next timer" took ~45 % of a core at priority 6. Prefer notifications to
  polling either way.
- **Internal RAM is the scarce memory.** `malloc()` and `new` go to PSRAM
  first (`CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=0`); ask for internal or DMA
  memory with `heap_caps_malloc` only where it is needed. TLS handshakes, task
  stacks and the display's transfers need it: when it ran out, the speech
  connection failed and retried until the board slowed down. Give tasks that
  never touch flash a PSRAM stack (`xTaskCreatePinnedToCoreWithCaps`), and
  check what each app keeps with RPC 54 · 70. A task that needs an internal stack
  but works only now and then can end when idle and be started again: the
  Camera's capture task does that (8 KB back while no camera is in use). The
  board's module manager (`module_scan`, `module_event`, 4 KB each, in the
  vendor BSP) stays for good once a module is first used.
- **Priorities:** tasks at or above LVGL's draw threads (priority 3) can starve
  the UI. Keep background work at 2 or below unless it blocks quickly. Swifty's
  bird renders at 1, below network and TLS work (2); its 10-second log line
  shows where each frame's time goes. Don't hold a mutex across slow work: a
  moment's contention raises the holder to the waiter's priority, and FreeRTOS
  keeps it raised until the task holds no mutex at all (the speech socket's TLS
  connect ran at 18-23 and froze the screen; it now runs in a helper task). A
  frame over 500 ms logs the running tasks with their base priorities.

## Keeping the UI fast

Measure on the board (RPC 11 and 54 · 67 to 54 · 70 below) before and after a change.
What the measurements taught so far:

- **LVGL redraws on every set**, of the same value too. Periodic updaters use
  `mui::set_text`, `set_hidden`, `set_bg_color` and the other `set_*`
  helpers, which leave an unchanged object alone; `bar_set` does the same.
- **Never lay the screen out while building a page.** `lv_obj_update_layout`
  lays out the whole screen; reading a size that way in a per-object helper
  made a page build quadratic. Read the size as set, or measure text with
  `lv_text_get_size`.
- **Fonts come from `mui::font`**, whose wrapper caches glyph metrics and
  kerning in front of tiny_ttf (its own lookups cost ~24 us a glyph).
- **Update pages in place when their shape is unchanged** (Glimdock's
  Systems page): building costs ~125 us an object on the PSRAM heap, plus
  layout and a whole-screen redraw.
- **Redraw on what is shown changing**: a clock showing minutes redraws a
  minute apart; a sensor's noise stays under a dead band.
- The display sends whole frames behind the panel's scan while LVGL renders
  the next one (`frame_sync.cpp`); a full-screen change reaches ~30 fps, the
  40 MHz QSPI link's limit.
- **The games share one engine** (`components/games_app/src/games_3d.h`): a
  camera with near-plane clipping, flat-shaded meshes drawn far faces first,
  faced solids drawn with hidden lines (Grid Siege's vector look), lit boxes,
  see-through shapes (shadows, glass) and particles, over the frame and raster helpers of `games_common.h`. A new
  game draws through it; a ray caster or voxel terrain draws its world only
  where that is faster, with the engine's meshes on top. Richer scenes build on
  modules over it, each usable on its own: `games_light.h` (a sun, sky light,
  fill, gloss, fog and three-shade ramps, so a paint keeps its hue in any
  light), `games_fx.h` (solid clouds that are never see-through, ballistic
  chunks, drops and water blades, splats, foam, tracks, ripples and weather
  motes, in fixed pools), `games_sky.h` (gradient, ridges, sun glow, clouds,
  birds; it skips what the land will cover), `games_terrain.h` (a cached height
  field, per-cell caches and a far-to-near scene), `games_model.h` (models of
  convex parts with decals, ordered by separating planes, with a silhouette
  outline; a wheel builder) and `games_vehicle.h` (a 4x4 on springs, dampers
  and anti-roll bars, rim-sampled wheels, grip by load and surface, lockers,
  low range, a winch; and what its tyres throw up and the body wears). Ridge
  Rally's dust uses `games_fx.h`; Ridgeback uses them all.
- **A game's own buttons, messages, menus and progress** (`games_engine.h`):
  `Hud::button` shows up to four buttons along the bottom (taps come back as
  `Input::button`), `Hud::toast` a message for a moment, `Game::menu()` a card
  of rows over the frame (`Input::choice`), and `Game::save()`/`load()` a blob
  the app keeps in NVS (`save<game>`), written on the LVGL task when the game
  raises `EV_SAVE` and given back to a new played run.
- **Games are bound by PSRAM bandwidth, not the CPU.** Each game draws a
  240 × 240 frame (three buffers in PSRAM) in its own task, and the frame's
  object doubles it straight into LVGL's buffer while LVGL draws: a 480 × 480
  image in between cost a whole extra write and copy per frame. The ray caster
  and the voxel terrain draw column by column into a transposed frame, so
  their writes run along memory, and the voxel map keeps height and colour
  side by side. The 10-second `games:` log line gives each game's drawing time
  by section; nine run at about 30 fps. Ridgeback, an open 3D world with a
  detailed truck, runs at about 23: code runs from PSRAM on this board, so each
  polygon and each library call costs far more than on a computer. Its log line
  breaks the scene down by kind (land, trees, truck, sky...); what made the
  difference was fewer calls, not fewer pixels: integer powers for `powf`,
  colour tables for the sky, lit colours cached per land cell, LOD cells and
  trees, one sine per wheel, decals sharing their face's light.

## Checks

```sh
python3 -m pip install -r tools/quality/requirements.txt
pre-commit install
pre-commit run --all-files
```

The project hooks run the ESP-Mosaico toolkit's checks from the workspace
(`../../submodule/esp-mosaico-utils`).

The difficulty curves of Skyglide, Ridge Rally, Tiltway, Grid Siege and Echo
Court have a simulation on the computer (fixed seeds, scripted input, each
game's own pilot playing real runs): after changing one of these games' tuning, check that a run still gets
through the gentle start, lasts a few minutes and can end each way.

```sh
cmake -S components/games_app/host_test -B build-host/games-sim -DCMAKE_BUILD_TYPE=Release
cmake --build build-host/games-sim && build-host/games-sim/games-sim
```

The shortcuts' programs (`shortcuts_program.cpp`: the format 1 migration,
checks, the interpreter's conditions, loops and limits, schedules) have host
tests: `host/render.py` builds `build-host/shortcuts-test`, or see the command
at the top of `host/shortcuts_test.cpp`.

## Diagnostics over ESP-Iris

The shell registers RPCs on service `0x4744` (18244), callable with
`python mosaico.py iris rpc --project projects/glimdock 18244 METHOD [--payload-hex HEX]`:

| Method | Payload | Reply |
| --- | --- | --- |
| 10 | none, or `01 r` / `02 e` / `03 m` | Orientation: accelerometer, gravity, rotation; force a rotation, toggle auto-rotate or set the axis map. While a game is played: the gyroscope, the turn about the vertical, the gyro's learned sense and its rest bias. |
| 11 | `01` resets | Frame statistics: frames, render, flush-wait and layout times, and how long frames take to reach the panel (rows; column strips at 90 and 270), with how many took over two refreshes (a seam shows) and how many column frames had their strips made taller so as not to outrun the scan. |
| 54 · 68 | none | Scrolls the biggest scrollable thing on screen back and forth for 3 s, as a finger would; RPC 11's statistics are reset at its start and logged at its end. |
| 54 · 66, then 54 · 69 | none | Mark, then CPU per task since the mark. |
| 54 · 67 | seconds (starts) / none (result) | Time spent in every LVGL timer callback, by address (symbolise with `addr2line`). |
| 54 · 70 | none | Internal and DMA memory (free, largest block, lowest, blocks) and every task whose stack is in internal RAM, with its unused bytes. |
| 24 | none | Camera facing and why (front or rear: the swivel and turn checks, the button, or face ID, which sets front when it recognises someone). |
| 30 | app (`00` launcher … `07` Gallery, `08` Webcam, `09` Interaction, `0A` Calculator, `0B` VPN, `0C` Games, `0D` Notes), then a Tools tab (`00` torch, `01` level, `02` compass; the old `03`–`05` open Calculator, Interaction and Webcam), a Glimdock page (`00` Systems, `01` Clock, … `0A` Agents) or a game's title screen (`00` Ember Crypt … `05` Ridge Rally, `06` Tiltway, `07` Grid Siege, `08` Echo Court, `09` Ridgeback, `FF` the picker) | Opens an app. |
| 40 | op `00` status; `01` begin (u32 size), `02` chunk, `03` commit, `04` abort; `05` status from an offset (u32) | The board configuration that `tools/mosaico-config.py` reads and writes. The status is longer than one reply: read it with `05` a page at a time until an empty page. |
| 41, 42 | text / `01`, `00` | Swifty says something / listens. |
| 43 | seconds, `01` (encode with no computer watching), rotation ÷ 90 + 1, `02` (YUV420) | A timed USB webcam session that ends by itself. |
| 44 | none | The last webcam session: USB setup, stream commits, frames, the microphone (reads, packets, empty packets, peaks, the computer's input level), the latest control requests. |
| 45 | none | The last webcam session's effect on the board: LVGL loop gaps, CPU windows, time per frame by stage. |
| 46 | 32-bit offset (little-endian) | The last webcam JPEG, 960 bytes at a time. |
| 47 | `01` held / `00` released / `02` a real press (down, then held 300 ms later) / `03` a touch / `04` a click (down, the click 250 ms later) | As the AI key: opens Swifty when needed and talks. The log times each step (Swifty shown, microphone open, connection, recognition). `03` and `04` wake the always-on display as a touch and the key do. |
| 48 | keyframes of 11 bytes, little-endian: ms from the start (u16), fingers down (0–2), then x, y of each finger (i16) | A scripted touch, for testing gestures such as a pinch without a finger on the glass. Points move in a straight line between keyframes with the same fingers; the panel is ignored until the last keyframe. |
| 49 | none / `01` / `02` / `00` | The always-on display: its state (off, dimmed or showing), timeout, seconds without use, times shown, clock draws and times dimmed (nothing is logged during webcam mode, where it only dims); `01` shows the clock now, `02` dims, `00` wakes the board. |
| 52 | a URL (`http://` or `https://`) / none | Starts a GET of the URL / its result: HTTP status, time, the default route and DNS servers in use, the start of the body. Where the board's traffic goes, with the VPN on or off. |
| 55 | none, or JSON text. Questions: `{"op":"list"}`, `{"op":"get","id":N}` (its program as JSON), `{"op":"log","id":N}` (its last run, step by step; id 0: the last test), `{"op":"next"}` (the next scheduled runs and the location); `"from":K` reads a long answer from byte K. Changes: `{"op":"save","shortcut":{...}}`, `{"op":"delete","id":N}`, `{"op":"run","id":N,"dry_run":true}`, `{"op":"fire","id":N,"as":"time"}` (as a trigger starts it: quiet, asking before what Home asks first; `as` time, every, boot, motion, button, home or sun), `{"op":"stop","id":N}`, `{"op":"test","shortcut":{...}}` (a dry run of one not saved; read it with `log` 0), `{"op":"enable","id":N,"on":false}`, `{"op":"location","lat":L,"lon":L}`, `{"op":"starters"}`, `{"op":"editor"}`, `{"op":"dry_run","on":true}` | Shortcuts (`shortcuts.h`, format in `shortcuts_program.h`): each one's triggers, steps, next run and last run, or a change (`{"reply":"ok"}` or `{"error":...}`). `dry_run` on makes every run a dry run (nothing sent to Swifty Home or the Interaction board, waits skipped) until a restart. Changes run on a helper task; replies are cut at the RPC's 1 KB. |

| 53 | none / `00` / `01` then text / `02` / `03` / `04` / `05` / `06` | The home screen: page, editing and layout (`@2` first, pages split by `\|`, keys by commas, hidden keys after `#`; a widget's key is `w2:` (half a row) or `w4:` (a whole row) and its kind, such as `w4:weather`; see `launcher_layout.h`). `00` resets the layout, `01` sets it from the text (one without `@2`, from before widgets moved, gets the two default widgets first), `02` and `03` start and end editing, `04` shows the hidden apps, `05` shows Settings and `06` opens Settings > Wi-Fi. The reply comes before the change. |
| 56 | `00` / `01` / `02` ssid `00` password / `03` ssid | The board's Wi-Fi (`board_wifi.h`) as JSON: the network, whether it is connected, its address and signal, whether it is saved or Vibe Mode's, the last join's result and the networks from the last scan. `01` scans first (read again for the results), `02` joins (no password: the saved one), `03` forgets a saved network. Passwords are never in the reply. |
| 54 | sub-command byte, then that feature's payload | Carries the newer features' RPCs (`components/iris_ext`): ESP-Iris holds at most 32 handlers and the board uses them all. The rows "54 · N" below are its sub-commands. |
| 54 · 65 | none / JSON: `{"op":"list"}`, `{"op":"open","index":N}`, `{"op":"delete","index":N}`, `{"op":"start"}`, `{"op":"stop"}`, `{"op":"text","text":"...","add_to":"file.md"}`, `{"op":"retry"}`, `{"op":"discard"}` | Notes (`notes_app.h`): none gives the state as JSON (the screen, whether it is busy, queued jobs, whether the NAS and the board's storage are there, words kept after a failed save, how many notes, the newest five file names, the last saved file and the last error). `list` reads the folder again, `open` opens and `delete` deletes the Nth newest of the last listing, `start` and `stop` dictate as the AI key held and let go (with Notes on screen), `text` saves the text as if dictated (Swifty's tidy-up and the save, without the microphone; with `add_to`, added to that note of the folder, or a new note when it is not there), and `retry` or `discard` the words kept after a failed save. Replies `{"reply":"ok"}`; the work runs on the app's worker. Never a note's text. |
| 54 · 64 | none / text: `agents`, `workspaces`, `schedules` or `read NAME` | Swifty's Paseo link (`swifty_paseo.h`): the text starts a read-only call to the configured daemon, as Swifty's tools make it (reply `started`, `busy` or `not configured`); none gives the last call's result as JSON: whether Paseo is set up and allowed, its URL, whether a password is set, the time taken and the start of the tool's text. Nothing here sends anything to an agent. |
| 54 · 63 | none / `01` / `02` then text / `03` then `c` or `f` | Through RPC 54 (`components/iris_ext`), sub-command 63: the weather widget's forecast (`weather.h`) as JSON: its state (`idle`, `locating`, `fetching`, `offline`, `failed`, `no_place`), the place shown and the one set, the temperature, today's high and low and the sky now, when it was updated and the last error. `01` fetches now, `02` sets the place (a city, `latitude,longitude`, or nothing for the network's location), `03` the units. The reply comes before the change. |
| 54 · 62 | none or `00` / `01` p / `02` [ms, u32 little-endian] / `03` / `04` p / `05` threshold, margin (u16 thousandths), frames (u8), liveness (u8), spread (u16 thousandths) / `06` ms (u16), what (u8: 1 faces, 2 identify) | Face ID (`face_id.h`), for testing from the Mac: the status as JSON (available, camera present, models loaded, embedding length, op and status line, enrolled profiles, tuning, average detect and embed times, the last result: op, result, profile, similarity, best similarity seen, head-movement spread, frames, ms; and the last look: result, motion, faces, profile, stranger, similarity, frames, ms); `01` enrols profile p (0–15), `02` identifies (0: 10 s), `03` cancels, `04` forgets p, `05` sets and saves the tuning, `06` looks (a camera shortcut's look: motion, and faces or identification). The reply comes before the change; read again for the result. Never an image, embedding or template. |
| 54 · 60 | none or `{"op":"list","from":N}`; or JSON: `{"op":"setup","name":"Owner","pin":"2468"}`, `{"op":"save","profile":{"id":N,"name":"Partner","signin":"pin","caps":["home_control"],"apps":{"glimdock":"hidden","home":"full"}}}` (no id: a new one), `{"op":"delete","id":N}`, `{"op":"lock"}`, `{"op":"switch","id":N,"pin":"1357"}`, `{"op":"settings","default":0,"lock_s":300,"elevated_lock_s":120}` | Profiles (`profiles.h`) as JSON, a page at a time (read again from `next`): who is signed in, full mode, whether the camera can sign in, the lock times, and each profile's sign-in, PIN and face (set or not), wrong tries, capabilities (bits in `profile_cap_t`'s order) and apps (one digit per slot, the slot a `ShellApp` value, 31 Settings: 0 hidden, 1 read-only, 2 full). Never a PIN or its hash. A change replies `{"reply":"ok"}` or `{"error":...}`, with a trusted computer's rights but the model's rules: a manager needs a PIN, full mode a face and a PIN (enrolled on the board), one manager stays. `switch` cannot enter full mode: that takes the face at the board. |
| 54 · 61 | `{"op":"set_pin","id":N,"pin":"135790"}` / `{"op":"unblock","id":N}` / `{"op":"off"}` | Recovery for a forgotten PIN, over USB only (refused over the network, even from a paired computer): a new PIN for a profile (its wrong tries forgotten), the wrong tries forgotten, or every profile and face gone, so the board behaves as before profiles. Anyone with the board on USB can do this, as they could reinstall the firmware. |

While the USB webcam is on, ESP-Iris is stopped: read 44–46 after it ends.

The weather widget's place and units are the `weather` section of the
configuration (RPC 40, which `tools/mosaico-config.py` drives, and Web
settings): `{"weather": {"place": "Lisbon", "units": "c"}}`. An empty place
follows the network's location from the time zone's lookup (ipapi.co, no
second request); the forecast comes from Open-Meteo (no key) every 30 minutes
on a task with its stack in PSRAM, and NVS keeps the last one for the next
boot. The host preview uses made-up weather (`host/weather_host.cpp`).

Profiles (`components/profiles`) gate the apps and Swifty's tools through
`profiles_can()` and `profiles_app_access()`; with none set up the board
behaves as it always has. A forgotten PIN is reset with RPC 54 · 61 over USB,
for example `python mosaico.py iris rpc --project projects/glimdock 18244 54
--payload-hex` with `3d` (61) followed by the JSON's bytes. The model's host
tests: `host/render.py` builds `build-host/profiles-test`, or on their own
`cmake -S components/profiles/test -B build-host/profiles-unit && cmake --build build-host/profiles-unit && build-host/profiles-unit/profiles-test`.

Notes (`components/notes_app`) keep to Swifty's folder through Files'
`files_swifty_*` calls (`files_app.h`: list, read, write, rename, delete, text
files only), under `Notes/` and the signed-in profile's name; the board's
storage (`/nand/mosaico/Notes`) holds a note only when no share is set up or
the NAS doesn't answer. Dictation and the tidy-up go through
`swifty_app_dictate_*` and `swifty_app_complete` (`swifty_app.h`); the app's
worker task (stack in PSRAM) does every blocking call, one job at a time. The
pure parts (titles, file names, the Markdown layout, the listing, Swifty's
reply) are `notes_model.cpp`, with host tests: `host/render.py` builds
`build-host/notes-test`, or on their own `cmake -S components/notes_app/test
-B build-host/notes-unit && cmake --build build-host/notes-unit &&
build-host/notes-unit/notes-test`. The preview shows made-up notes
(`host/notes_host.cpp`, `notes-*` captures).

Machine control (restart, shut down or start a machine through the
collector's `/api/v1/control`, Glimdock's `collector-rs/docs/CONTROL.md`) has
one gate on the board, `components/mosaico_shell/src/machine_policy.cpp`, as
shortcuts have `shortcuts_policy.cpp`: full mode with the capability ticked and
Glimdock fully open, nothing without profiles. Glimdock asks it before showing
its power buttons and again just before sending; Swifty's `restart_machine` is
offered only when it allows, and only opens Glimdock's confirmation. The model
(`third_party/glimdock/firmware/src/machine_control.h`: the signed message,
ids, keys, the targets answer) has host tests: `host/render.py` builds
`build-host/machine-control-test`. The network task signs with the device key
(NVS `homelab`: `ctl_dev`, `ctl_key`, set by `tools/mosaico-config.py`'s
`glimdock.control_device` and `control_key_file`), which never leaves the
board and never goes in a log, a screenshot or the repository. The preview
draws the power sheet's steps with made-up targets (`glim-power-*` captures).

The VPN's settings and its switch are the `vpn` section of the configuration
(RPC 40, which `tools/mosaico-config.py` drives: `{"vpn": {"on": true}}`
connects), and `--status` shows its state, last handshake, traffic and errors
in words. RPC 52 shows where traffic goes: send a URL (`http://` or
`https://`, as hex) to start a GET of it, then call it with no payload for the
HTTP status, the default route and DNS servers in use and the start of the
body; a what's-my-IP address gives the public address the board leaves from.
Never put a real WireGuard key in a log, a screenshot, an issue or the
repository.

The tunnel's MTU is 1280 unless the configuration sets one (`mtu`, or `MTU =`
in a pasted .conf): WireGuard's usual 1420 makes encrypted packets of nearly
1500 bytes, which paths such as a phone hotspot drop, so TLS handshakes and
pages stalled while small requests worked. lwIP announces and uses a TCP MSS
of the interface's MTU less 40 bytes. A split tunnel (AllowedIPs without
`0.0.0.0/0`) routes only the network around its own address, and uses its DNS
servers only when they lie inside it; devices on the VPN reach Web settings at
the tunnel's address when the server forwards between its peers and the
board's AllowedIPs cover theirs.

`tools/asr-stream-test.py` streams speech to the realtime ASR endpoint as
Swifty does (5, 15, 30, 60 s, optionally after the connection waited open),
to see where a server ends sessions; `--mock` tries it on a local server.

The VPN needs `CONFIG_ESP_NETIF_BRIDGE_EN=y` (in `sdkconfig.defaults`; see
the note there). A build directory made before it keeps its own
`build/sdkconfig`: delete that file, or set the option in menuconfig, or the
VPN refuses to start.

## Releasing to Mosaico Ideas

`mosaico-ideas.json` describes the store listing (category 27, Smart Home);
its covers, icon, website text and the Chinese font subset live in `store/`.
From the workspace root, with `libraqm` installed (`brew install libraqm` or
your distribution's `libraqm0`) and a Python environment holding
`submodule/esp-mosaico-utils/mosaico-tools/requirements-ideas.txt` and
`submodule/esp-mosaico-utils/ESP-Iris/components/esp_iris/tools/requirements.txt`:

```sh
# 1. Bump the version in CMakeLists.txt (project(glimdock VERSION ...)) and in
#    sdkconfig.defaults (CONFIG_APP_PROJECT_VER, which the build uses; an
#    existing build/sdkconfig keeps its own copy), then build the bundle
idf.py -C projects/glimdock -D ESP_IRIS_PYTHON="$(which python)" system-update-bundle
# 2. Package and check it (offline)
python mosaico.py project package --project projects/glimdock --output projects/glimdock/dist/glimdock-VERSION.zip
python mosaico.py project validate projects/glimdock/dist/glimdock-VERSION.zip --json
# 3. Upload as a draft (first time --create; later --update PUBLIC_ID)
python mosaico.py account login
python mosaico.py project upload projects/glimdock/dist/glimdock-VERSION.zip --create --yes --json
```

Only a draft can be replaced with `--update`: while a version is in review it
is refused (PROJECT_UNDER_REVIEW), and once the listing is published the next
version has to be started on the website, signed in, before a ZIP goes to it.

Covers, GIFs and the tour video come from the desktop preview's demo data,
never from a real board: those would show your own hosts, rooms and photos.
Regenerate them after UI changes (Pillow, ffmpeg and Chrome needed):

```sh
MOSAICO_PREVIEW_RECORD=1 GLIMDOCK_DIR=... python3 projects/glimdock/host/render.py \
    --output projects/glimdock/build-host/media-raw --home-fixtures projects/glimdock/host/fixtures/swifty-demo
python3 projects/glimdock/host/media.py projects/glimdock/build-host/media-raw
```

The store takes still covers only (no animated GIFs); the video goes in as an
attachment. If the Chinese
description changes, regenerate `store/fonts/NotoSansSC-Regular-subset.ttf`
with `pyftsubset` for its characters (the font is OFL; keep
`store/fonts/NotoSansSC-OFL.txt`).
