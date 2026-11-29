# Glimdock for ESP-Mosaico

A full-screen shell for the [ESP-Mosaico](https://github.com/esp-mosaico) board
(ESP32-S31, 480 × 480 AMOLED): a home screen like a phone's, with a homelab
dashboard, a smart-home wall display, an AI assistant, dictated notes, a camera,
a file browser, a USB webcam, a WireGuard VPN, a set of tools and ten retro 3D
games, all native ESP-IDF and LVGL.

It runs as an ordinary ESP-Mosaico Idea: it installs into the application slot
next to Vibe Mode, starts on Vibe Mode's Wi-Fi (or a network you choose in
Settings > Wi-Fi), keeps its storage, and leaves the bootloader, Vibe Mode and
their settings alone.

![Glimdock on the ESP-Mosaico: the launcher](store/covers/01-launcher.png)

| Launcher | Glimdock | Swifty | Home | Tools | Games |
| :---: | :---: | :---: | :---: | :---: | :---: |
| ![The launcher, Settings and Web settings](docs/media/launcher.gif) | ![A tour of Glimdock's pages](docs/media/glimdock.gif) | ![Swifty listening, thinking and answering](docs/media/swifty.gif) | ![Home's rooms, lights and music](docs/media/home.gif) | ![The spirit level](docs/media/level.gif) | ![The ten games: Ember Crypt, Starbore, Skyglide, Jellystorm, Lunar Flip, Ridge Rally, Tiltway, Grid Siege, Echo Court and Ridgeback](docs/media/games.gif) |

| Shortcuts | Profiles | Notes | Wi-Fi and VPN |
| :---: | :---: | :---: | :---: |
| ![Shortcuts: the editor, a shortcut's steps, and ready-made ones for the camera, the VPN and Swifty](docs/media/shortcuts.gif) | ![Profiles: who uses the board, a profile's apps, the lock screen and face sign-in](docs/media/profiles.gif) | ![Notes: a dictation as it is heard, Swifty tidying it, and the titled note](docs/media/notes.gif) | ![Settings > Wi-Fi and the VPN](store/covers/08-network.png) |

A 90-second tour: [docs/media/glimdock-tour.mp4](docs/media/glimdock-tour.mp4).
All of these are rendered from the desktop preview's demo data (`host/media.py`).

## Apps

| App | What it does |
| --- | --- |
| **Glimdock** | Homelab dashboard for a [Glimdock](https://github.com/gkostadinov/glimdock) collector: hosts, services, alerts, operations and the Kordlet agent chat; in full mode, restart, shut down or start the machines the collector allows (see [Machine control](#machine-control)). |
| **Home** | Wall display for a self-hosted [Swifty Home](https://github.com/gkostadinov/swifty-home) hub: rooms, lights and scenes, music, TV, switches, air conditioning (power, temperature, mode, fan), the 3D printer, the pet feeder and litter box, and any other device the hub lists, paired with a one-time display code. What a display may see and control is the hub's choice, per device and per person (each profile can pair as a display of its own), including integrations the owner opens to it, such as Trinity mode with a tap to confirm. |
| **Swifty** | Voice and text assistant: any OpenAI-compatible model, push-to-talk speech recognition over WebSocket (your words show as you speak, with a server that sends partial results; dictations of up to five minutes, which carry on through a dropped connection), optional Tavily web search, and tools to open apps and drive the board (lights, IR TV remote, Interaction board), make shortcuts, and read and message your [Paseo](https://paseo.sh) agents. Holding the mic while it answers stops it and adds what you say to your question. Each profile's chats are kept on the NAS and come back when it signs in; the Chats button lists them, named by topic, to reopen or delete. A developer mode, for profiles allowed it, answers with code. It keeps notes, lists and schedules in its own folder on the NAS (the only place it may write), and sets reminders that come up over any app with a chime and a buzz, once or every day, weekday or week. |
| **Notes** | Dictated notes (see [Notes](#notes)): tap the mic or hold the AI key and speak; Swifty fixes misheard words, punctuation and paragraphs, gives the note a title, and it is saved as Markdown in Swifty's folder on the NAS, where a computer or phone opens it too. List, read, rename, add to and delete notes, those written elsewhere included. |
| **Camera** | Viewfinder, filters and photos for the camera module; finds front or rear by itself, gallery (tap for the photo alone, double-tap or pinch to zoom), NAS sync. The same camera signs people in to their profile by face, on the board. |
| **Files** | The board's NAND storage and SMB shares, with image and text previews. |
| **Tools** | Torch, spirit level and compass. |
| **Webcam** | The board as a USB webcam with its microphone (UVC MJPEG 1280 × 720 or 640 × 480, and a UAC2 48 kHz mic; on a Mac, [MosaicoCam](https://github.com/gkostadinov/mosaico-cam) adds filters, upscaling and voice clean-up). |
| **Interaction** | The Interaction module: its buttons, PIR motion, light sensor, six LEDs and an IR remote for the TV. |
| **Calculator** | A four-function calculator. |
| **Shortcuts** | The shortcuts' editor (see [Shortcuts](#shortcuts)): every shortcut, its steps, starts and last run, and new ones in a few taps. |
| **VPN** | A WireGuard client: while it is on, all of the board's internet traffic, DNS included, goes through your WireGuard server. A big switch, the connection's state in plain words, its address, last handshake and traffic, and connect at start-up. |
| **Games** | Ten retro 3D games drawn in software on one small engine, each with a title screen where it plays itself and a best score: **Ember Crypt**, a lantern-lit crawl through ray-cast crypts (gather the shards, keep the ember fed, flare the wisps away); **Starbore**, a flat-shaded neon tunnel flyer (thread the gates, sweep up orbs, pulse a gate away); **Skyglide**, a glider over voxel hills at golden hour (thread the hoops, keep your lift up, dodge the spires, crosswinds and downdrafts of each new stage); **Jellystorm**, a wave shooter against swarms of glowing space jellies (pearls for bigger guns, a pulse bomb, a mother jelly every fourth wave); **Lunar Flip**, a moonbase pinball table (bumpers, slingshots, lanes that raise the multiplier, drop targets, a ball save, nudge and tilt); **Ridge Rally**, a gravel stage through autumn pines against a clock that tightens at every checkpoint (rivals to pass, puddles, rocks and logs, a car that can be wrecked, a boost); **Tiltway**, a glass marble rolled along floating stone tiles at dusk, gate to gate against the clock (ramps, bridges, gaps to hop, crumbling tiles, ice, boost pads, bumpers and moving platforms; the world leans with the board); **Grid Siege**, a tank battle in glowing vector lines with hidden lines (rival tanks from every side on the radar, blocks for cover, skimmers and darts in later stages; turn the board to turn the tank); **Echo Court**, a paddle duel down a neon tunnel (the ball's depth rings the walls, bounces echo across them, and moving or twisting the board as you hit curves the ball past a rival that speeds up each stage); **Ridgeback**, an off-road expedition in a 4x4 pickup across four regions (Pine Ridge, Birch Hollow, Red Mesa and Frost Pass): real suspension on rocks, mud, sand, rivers, ice and deep snow, low range, lockers and aired-down tyres, a winch to a tree or a rock, jobs from camps (cargo to deliver, places to scout, timed trials), places to find for the logbook, fuel, repairs and ten upgradeable parts, reputation that opens the pass to the next region, day and night, rain, dust and snow; it never ends, and your progress is kept. About 30 frames a second on the board (Ridgeback about 23). Played by touch, or by tilting the board (accelerometer; levelled to however it is held during a short countdown, with a Flip switch for up and down), turning it to look around (gyroscope) and shaking it for each game's action; the Interaction module's buttons and lights join in when it is fitted. Short retro sound effects at Glimdock's sound volume. |
| **Settings** | Profiles (who uses the board and what each may do), Wi-Fi (scan, join with a password, hidden networks, forget), weather (a place or the network's location, °C or °F), brightness, the home screen's hidden apps, the always-on display, haptics, auto-rotate, the panel's corner radius, time zone, camera options and Web settings (servers and keys from a browser). |

Every app works from the board's own settings; nothing points at a particular
server until you configure it.

### Games

| Ember Crypt | Starbore | Skyglide |
| :---: | :---: | :---: |
| ![Ember Crypt: a lantern-lit crawl through crypts](docs/media/games/crypt.gif) | ![Starbore: a neon tunnel flyer](docs/media/games/starbore.gif) | ![Skyglide: a glider over hills and lakes](docs/media/games/skyglide.gif) |
| Gather the shards before the ember's oil runs out | Thread the gates of a twisting neon bore | Ride the thermals through the golden hoops |
| **Jellystorm** | **Lunar Flip** | **Ridge Rally** |
| ![Jellystorm: a wave shooter against space jellies](docs/media/games/jellystorm.gif) | ![Lunar Flip: moonbase pinball](docs/media/games/pinball.gif) | ![Ridge Rally: a gravel stage against the clock](docs/media/games/rally.gif) |
| Hold back the glowing swarm, wave after wave | Light the lanes and drop the targets | Gravel, pines and hairpins against the clock |
| **Tiltway** | **Grid Siege** | **Echo Court** |
| ![Tiltway: a glass marble on floating stones](docs/media/games/tiltway.gif) | ![Grid Siege: a tank battle in vector lines](docs/media/games/siege.gif) | ![Echo Court: a paddle duel down a neon tunnel](docs/media/games/echo.gif) |
| Roll the marble gate to gate before time runs out | Tank against tank, a radar and blocks for cover | Curve the ball past a rival that keeps getting quicker |
| **Ridgeback** | | |
| ![Ridgeback: an off-road expedition in a 4x4 pickup](docs/media/games/ridgeback.gif) | | |
| Haul cargo, find what's out there, kit out the truck | | |

### Home screen

The icons sit on pages, as on a phone: swipe left and right between them, with
dots at the bottom for the page you are on. Each page holds rows of four icons,
and widgets: half a row or a whole row, on any page.

Widgets show Glimdock's load, Home's lights or music, Swifty, the battery, a
clock, the date, the next reminder, the network (Wi-Fi and the VPN) or the
**weather**: the temperature, the sky, today's high and low and, as a whole row,
the next five hours. The weather comes from [Open-Meteo](https://open-meteo.com)
every 30 minutes for the network's location (the time zone's lookup) or a place
set in Settings or Web settings, and the last forecast shows at once after a
restart.

Hold an icon, or an empty spot, to edit the home screen. The icons jiggle, and:

- **Move** an icon or a widget by dragging it. The others make room. Hold it at the left or
  right edge to turn the page; an empty page waits at the end for a new one.
  Dropping on a full page moves that page's last icon on to the next.
- **Hide** an icon (or remove a widget) with the − at its corner. Settings
  can't be hidden: it is the way back. The **+** at the top left opens the
  widget gallery, and from it the hidden apps; tap one to put it back. Tap a
  widget while editing to change what it shows or its size. **Reset home
  screen** (Settings, Home screen) restores the original arrangement.
- **Done**, or a tap on an empty spot, ends editing.

The arrangement is saved in the board's NVS after every change and survives
restarts and updates. A new app in a later firmware lands at the end of the
last page. Shortcut tiles (one-tap actions) live on the same pages and move
and hide like apps.

### Always-on display

After a while without a touch or the AI key (2 minutes by default; 30 seconds
to 10 minutes, or off, in Settings) the app fades to low light for its last few
seconds (10, or a third of a 30-second wait), as a phone's screen does. Then
the screen becomes a dim clock on black: the time, the date, the next reminder
within a day and the battery. The AMOLED lights only those pixels, at a tenth of
your brightness (2 to 6 %). The clock is drawn once a minute and moves a few
pixels each time against burn-in, and the app under it stops drawing and
polling meanwhile (Glimdock's pages, Home's hub, Swifty's bird). A touch, the AI
key or a due reminder brings back the app as it was, at full light; that touch
or key press does nothing else.

It stays off in the camera's viewfinder, while Swifty listens or answers, and
while a reminder or the screen light is up. In USB webcam mode the screen dims
the same way, down to the clock's light, but the clock stays away: the
webcam's page stays on screen. Wi-Fi stays connected (no modem sleep), so
Glimdock keeps its data current and the AI key starts listening at once.

### Shortcuts

Small programs on the home screen, like Shortcuts on a phone: "All lights off",
"Evening", or your own. A shortcut is a name, an icon, a colour, its steps and
what starts it.

- **Steps**: Swifty Home commands (lights, brightness, colour or white, scenes,
  switches, the air conditioning, the TV, the speaker, feeding the pet), a
  **TV remote** key from the Interaction module's infrared LED, the Interaction
  module's **lights**, the **screen's brightness**, **open an app**, the
  **flashlight**, the **VPN** on, off or the other way (waiting until it
  connects), **take photos**, **ask Swifty** a question (about a photo it takes
  first, if you like) and show the answer, **wait**, **show a message**, **run
  another shortcut** and **stop**.
- **Logic**: **if / else if / otherwise** on the time, the day, a device's state
  or temperature, motion or a button on the Interaction module, the light
  level, the Wi-Fi, the VPN, the battery, a variable, or **what the camera
  sees** (with and, or, not); **repeat** a number of times or while something
  holds; **variables** to count with.
- **Starts**: a tap on its tile, a time on chosen days, every few minutes within
  hours you choose, sunrise or sunset (for a location set in Web settings), the
  board starting, motion or a button on the Interaction module, a Swifty Home
  device turning on, off or past a temperature, or **the camera seeing
  something**. A switch turns a shortcut's automatic starts off.
- **The camera** (the camera module) can look for movement, anyone, someone it
  knows (a profile with a face), someone it doesn't know, one particular person,
  or a thing you describe in words ("a parcel at the door", "the cat on the
  sofa"). As a start, it looks for a second or two every few seconds (you choose
  how often, and how long before it may start the shortcut again); frames and
  faces never leave the board. For a thing, it waits for movement, then Swifty
  looks at a photo (deleted afterwards) and says yes or no; that photo goes to
  your model server, nothing else does. A sign-in by face always comes first.

A tap runs it: the tile shows a spinner, then a tick or a cross, and a toast
says how it went or which step failed. Steps the hub asks to confirm (the TV's
power, Movie) are confirmed by the tap, and asked on screen when nobody tapped.
Limits keep a program from running away (steps, loop rounds, two hours, three
shortcuts deep), and each shortcut keeps a log of its last run.

Make and change them three ways:

- **Web settings**: a block editor with nested ifs and repeats, triggers, and a
  dry-run **Test** that shows each step's log before you save.
- **On the board**: the **Shortcuts** app on the home screen lists them, shows a
  shortcut's steps, starts and last run in words, runs, tests and switches
  them, and makes the common ones in two taps: lights and scenes, or under
  **More** the VPN on or off, a photo, a photo and a chime when someone is at
  the camera, a stranger alert, and "What do you see?".
- **Swifty**: "turn off the hall lights at 11 on weeknights" (its tools write,
  check, test, run and delete them). A shortcut that would start by itself asks
  you to allow it on the board first.

They are kept on the board (up to 24) and survive restarts and updates; ones
made by earlier versions carry on as they were. Tiles move and hide like apps.

### Profiles

Profiles decide who uses the board and what each may do. Each profile has its
apps (hidden, read-only or full; Glimdock hidden for one profile, Home
read-only for another), what Swifty may do for it (Home, the board's lights and
remote, web search, shortcuts, Paseo, a developer mode for code), and whether
it may change the network or the profiles.

- **Sign-in**: none (Guest), a PIN, or a face. A face falls back to the PIN:
  **Use PIN** appears after a failed try, and the PIN pad comes up by itself
  after three. **Full mode**, which allows the risky things (developer mode,
  Paseo, and powering machines when the collector offers it), signs in the same
  way and needs both a face and a PIN set. Adding a face takes three poses
  (straight, then a little to each side), and **Add another look** keeps three
  more (with glasses, a hat); a profile matches by its closest one. Faces are
  matched on the board by the camera module and never leave it. A glance is
  enough: there is no head-movement check by default, so a good photo of you
  could pass it (`face_id_set_liveness` turns the check on). PINs are stored only as salted hashes, and
  wrong tries wait longer each time.
- **Each profile has its own home screen**: what one moves, hides or adds
  stays theirs. A profile starts from the board's home screen as it was
  before profiles.
- **Each profile can pair with Swifty Home on its own** (Home, Settings,
  "Pair this profile separately"), as a display named "Mosaico · <name>", so
  the hub can share devices with each person differently. Until then a
  profile uses the board's pairing, as Guest does.
- **Guest** is what the board shows when nobody is signed in: by default Home
  and Swifty read-only, Tools, the Calculator and Games. The board goes back to
  it after five minutes unused (two in full mode).
- **The lock screen** comes up when the board locks and at start: "Who's
  using it?". Waking the board (a touch, the AI key) looks for a known face
  for a few seconds and signs that person straight in, back in the app they
  were using. Not recognised: tap your profile for its PIN pad, or Guest to
  carry on as a guest. The camera runs only while it looks.
- **Set them up** in Settings, Profiles (the badge in the status bar switches
  or locks), or in Web settings. Until a profile exists, the board works as it
  always has. A forgotten PIN is reset over USB from the computer
  (`CONTRIBUTING.md`, RPC 54 · 61).

### Machine control

In **full mode**, Glimdock can restart, shut down or start the homelab machines
that your collector allows this board: Proxmox VMs and containers, and a
Proxmox node (restart only). The collector decides which machines and which
actions ([machine control](https://github.com/gkostadinov/glimdock/blob/main/collector-rs/docs/CONTROL.md),
off until you set it up there); the board decides who may ask: only a profile
signed in to full mode with **Restart machines** ticked, and never
without profiles.

- Pick the host first (the system picker at the top): **All systems** shows no
  power buttons. A machine the collector allows shows a power symbol: on its
  card in **Guests**, and as a **Power** card at the end of a host's
  **Overview**. A tap
  offers what fits its state (restart and shut down while it runs, start while
  it is stopped), then asks **Restart Lab VM?** before anything is sent.
- A protected machine (the node that runs the collector, or one its operator
  marked) asks once more. The answer shows on the screen; the machine's state
  follows on the next reading.
- Swifty's `restart_machine` lists the machines and opens the same
  confirmation on the screen. Swifty never restarts anything by itself.
- The board signs each action with its own key, which never leaves it. Set it
  up once, from the collector's `glimdock-collector control-key` output:

  ```json
  {"glimdock": {"control_device": "mosaico", "control_key_file": "~/.config/glimdock/mosaico-control.key"}}
  ```

  with `tools/mosaico-config.py --config-file` (both files mode 0600). It
  applies at once, without a restart.
- More machines are added on the collector, not on the board (its
  `collector-rs/docs/CONTROL.md`, "Add or remove a machine later").

### Paseo agents

Swifty can work with your [Paseo](https://paseo.sh) agents: "what are my agents
doing?", "what did the homelab agent say?", "tell it to check the NAS disks",
"run the nightly schedule now". It lists agents and their state, reads an
agent's latest activity, sends a message to one or starts one in a workspace,
and lists or runs schedules. Anything that makes an agent act shows a card on
the board first and happens only on a tap. "My agent" means a Paseo agent; on a
profile that may not use Paseo (a guest), Swifty says to sign in first.

Once an agent has a task from Swifty (or when you ask Swifty to follow one),
a card in the chat follows its work: its state, the time so far and its newest
steps (thoughts, tools, its task list), every few seconds. When it finishes,
fails or waits for your permission, Swifty tells you the result, so you can ask
more about it. It keeps following while the board locks or someone else uses
it, showing them nothing, and tells you the result when you sign in again. Tap
Stop following to stop; following ends after half an hour.

Set the daemon's address and password in Web settings (Paseo) or in the
`swifty` section of the configuration (`paseo_url`, `paseo_token`, and
`paseo_provider` if Swifty may start new agents). The daemon has to listen on
the network (`paseo daemon config set daemon.listen ...`) with a password set.
That password gives full control of the daemon, so reach it over the VPN or
HTTPS (`paseo_ca` for a private certificate), and allow Paseo only to profiles
that should have it.

### Notes

Dictate a note, and Swifty tidies it up and files it:

- **Dictate:** tap the mic (tap again to finish), or hold the AI key while
  Notes is open and let go to finish. The words show as they are recognised,
  through Swifty's speech service; a dictation may last five minutes. Open a
  note and tap **Add** to dictate more onto its end.
- **Tidied by Swifty:** Swifty's model fixes words that were clearly misheard,
  adds punctuation and capitals, splits the text into paragraphs (a list where
  you listed things), and gives the note a short title. It keeps your words and
  meaning, and adds nothing. If the model can't be reached, the note is saved
  as heard, titled "Dictation" and the day.
- **Saved as Markdown** in Swifty's folder on the NAS (Web settings, Files:
  the `swifty` share and folder), under `Notes/`, named
  `YYYY-MM-DD HHMM Title.md`. The tidied text comes first and the words as
  heard stay under a last "Original dictation" heading, so nothing is lost.
  The board's Files app, a computer and a phone all open them.
- **Each profile** keeps its notes in its own folder, `Notes/<profile name>/`,
  and sees only those (with no profiles set up, `Notes/` itself). Guest has no
  Notes until the owner allows it; a profile with Notes read-only can read but
  not dictate, rename or delete. A profile without Swifty gets its dictation
  saved as heard.
- **Without a share** (or while the NAS doesn't answer), notes are kept on the
  board's storage and marked "on the board"; once the NAS answers, they move
  over by themselves.
- **Notes from elsewhere:** any `.md` or `.txt` file in the folder shows in the
  list, titled by its first `# ` heading or its name, newest first. Rename one
  and its file is renamed too; delete asks first.

### VPN

The VPN app connects to one WireGuard server (a peer, in WireGuard's terms) and,
while it is on, sends all of the board's internet traffic through it: the tunnel
becomes the default route, and DNS goes to the servers the configuration names,
through the tunnel. The local network stays direct (as `wg-quick` leaves it), so
an SMB share or a Swifty Home hub on your LAN is still reached at home. The
tunnel's own packets go straight out over Wi-Fi.

Set it up with a standard WireGuard `.conf` for the board, made on your server
as for any client with `AllowedIPs = 0.0.0.0/0`. Paste it (or pick the file) in
Web settings, or load it with `tools/mosaico-config.py` (`"vpn": {"conf_file":
"~/path/board.conf"}`; the file must be mode 0600). The fields can also be set
one by one. Keys never leave the board: Web settings and `--status` show only
whether each is set, plus the board's own public key, to give the server.

- **While on, nothing goes around the tunnel.** If the server stops answering,
  internet traffic waits until it is back (the app says so in plain words);
  switch the VPN off to use the network directly.
- **Reconnects** by itself after Wi-Fi drops or the server restarts. A server
  given by name is looked up again (over Wi-Fi, with the network's DNS) when
  Wi-Fi comes back or while it does not answer.
- **Connect at start-up** is a switch on the app's screen and in Web settings.
- **A server at home** (on the board's own internet connection) still carries
  the traffic, but the address the internet sees stays your home's: the
  tunnel's counters on the app's screen show the traffic going through.
- **Swifty** can tell the VPN's state and switch it ("turn on the VPN").
- **A 1280-byte tunnel** (MTU) by default, small enough for phone hotspots and
  mobile networks; set another in Web settings or as `MTU =` in the file.
- **Web settings** shows the board's tunnel address as well while the VPN is up.
- **For now:** IPv4 only (IPv6 entries in the file are skipped; the board has no
  IPv6 internet address of its own), one peer, and either everything
  (`0.0.0.0/0`) or the tunnel's own network: other split-tunnel networks are not
  routed. A split tunnel uses the file's DNS servers when they are inside the
  tunnel's network. `PersistentKeepalive = 25` helps behind NAT.

## Hardware

- ESP-Mosaico main board (ESP32-S31, 16 MB flash, PSRAM, 480 × 480 CO5300 AMOLED,
  touch, BMI270, speaker and microphone).
- Optional: the camera module (Camera, webcam) and the Interaction module
  (LEDs, buttons, IR).

## Build and install

Glimdock builds inside an [esp-mosaico-vibe](https://github.com/esp-mosaico/esp-mosaico-vibe)
workspace, which provides ESP-IDF 6.2, the board support package, ESP-Iris and
the `mosaico.py` tool. Set the workspace up as its README describes, then clone
this repository into its `projects/` folder:

```sh
git clone --recurse-submodules https://github.com/esp-mosaico/esp-mosaico-vibe.git
cd esp-mosaico-vibe
git clone https://github.com/gkostadinov/glimdock-mosaico.git projects/glimdock

# Build (in an ESP-IDF 6.2 environment)
idf.py -C projects/glimdock build

# Install into the board's application slot over ESP-Iris (USB or paired Wi-Fi)
python mosaico.py iris app-update --project projects/glimdock
```

`MOSAICO_UTILS_ROOT` in the environment points the build at another
`esp-mosaico-utils` checkout.

### Glimdock's data layer

The Glimdock app compiles Glimdock's own `network.cpp` and model headers from
[`third_party/glimdock`](third_party/glimdock) (MIT). To build against a live
Glimdock checkout instead, set `GLIMDOCK_FIRMWARE_DIR` to its `firmware/` folder.

## Configure

Each app has its own setup on the board. To set everything from a computer in
one go, over ESP-Iris:

```sh
python3 projects/glimdock/tools/mosaico-config.py --template > mosaico.json
# fill in mosaico.json, then:
python3 projects/glimdock/tools/mosaico-config.py --config-file mosaico.json
python3 projects/glimdock/tools/mosaico-config.py --status
```

The file holds keys and passwords: keep it private (mode 0600) and out of version
control. Glimdock's private chat reader is set up with
`tools/private-reader-mosaico.py` (it needs a Glimdock checkout in `GLIMDOCK_DIR`).

Or from a browser: switch on **Web settings** in Settings and open the address it
shows on a computer or phone on the same network, with the six-digit code shown
under it. The page edits the same settings (Swifty, Glimdock, Home pairing, Files
shares, the VPN, the always-on display). Saved keys never leave the board; the page shows only whether each is
set. It is plain HTTP on your network, so switch it on only while you use it: it
turns itself off after 10 minutes unused, after 5 wrong codes and at every
restart.

## Privacy

The board only talks to the servers you configure: your Glimdock collector,
Swifty Home hub, model and speech servers, Tavily, SMB shares and your WireGuard
server (and, for a camera shortcut looking for a thing, the photo it asks your
model server about). One exception:
with the time zone set to **Automatic**, it asks `ipapi.co` for the time zone of
its public IP address once Wi-Fi is up (and twice a day after that). Pick a time
zone in Settings to turn that off.

Settings and pairings live in the board's NVS and survive updates. The USB webcam
sends video, and reads its microphone, only while a computer has that stream open.

Swifty's chats are kept in its folder on the NAS share (`Chats/profile-N/`), one
folder a profile, without photos, and never Guest's. They show only to the
profile they belong to; deleting a profile deletes its chats. Anyone who can
read that share can read them too, as with Notes.

## Development

- **Desktop preview:** `host/render.py` renders the launcher, Glimdock and Home
  to PNGs through LVGL's software renderer. Build the device project once first,
  and set `GLIMDOCK_DIR` to a Glimdock checkout (for its preview shims and demo
  snapshot).
- **Screenshots, GIFs and video:** `host/media.py` turns a recorded preview run
  (`MOSAICO_PREVIEW_RECORD=1`) into the store covers, the GIFs above and the
  tour video. It needs Pillow, ffmpeg and Chrome (for the web settings page).
- **Diagnostics over ESP-Iris** (service `0x4744`): see [CONTRIBUTING.md](CONTRIBUTING.md).
- **Partitions:** `partitions.csv` is the table Vibe Mode 0.4.1 installs; the
  firmware writes only the application slot. `partitions.factory-0.2-layout.csv`
  is the original ESP-Claw factory table, for boards that still have it.

### Layout

| Path | Contents |
| --- | --- |
| `main/` | Entry point: ESP-Iris boot probe, NVS, Recovery, then the shell. |
| `components/mosaico_shell` | Display, touch and LVGL, the board's Wi-Fi (`board_wifi.cpp`; Settings > Wi-Fi is `wifi_settings.cpp`), the home screen (`launcher_apps.cpp` lists its apps, `launcher_layout.cpp` keeps their pages) and Settings, app switching, auto-rotate, haptics, tear-free frame sync, time zone, ESP-Iris services. |
| `components/mosaico_ui` | The shared AMOLED UI kit: Inter fonts, controls, keyboard, icons. |
| `components/glimdock_port` | The Glimdock app on Glimdock's data layer. |
| `components/arduino_compat` | The small Arduino API subset Glimdock's `network.cpp` uses, on ESP-IDF. |
| `components/home_app` | The Swifty Home wall display. |
| `components/swifty_app` | The Swifty assistant: 3D bird, chat, speech, tools. |
| `components/camera_app` | Camera, filters, photos and gallery. |
| `components/files_app` | NAND and SMB file browser; Swifty's folder for other apps (`files_swifty_*`). |
| `components/notes_app` | The Notes app: dictation, Swifty's tidy-up, the notes as Markdown files (`notes_model.cpp`, tested on the host), its screens. |
| `components/tools_app` | Tools (torch, level, compass) and the Calculator, Interaction and Webcam apps on the same screen. |
| `components/vpn_app` | The VPN: WireGuard ([esphome/wireguard](https://github.com/esphome-libs/wireguard), BSD-3-Clause) with the routing around it, its screen and settings. |
| `components/games_app` | The Games app: the picker and title screens, and ten games on one engine (`games_3d.h`: camera, clipping, flat-shaded meshes, faced solids with hidden lines, boxes, see-through shapes, particles; plus a ray caster and voxel terrain where those draw a world faster; and, for richer scenes, `games_light.h` (sun, sky light, gloss, fog, colour ramps), `games_fx.h` (solid clouds, flying chunks and drops, splats, tracks, ripples, weather), `games_sky.h`, `games_terrain.h` (cached height fields, a far-to-near scene), `games_model.h` (models of convex parts with decals, ordered without a depth buffer, an outline) and `games_vehicle.h` (a 4x4 on springs, what its tyres throw up and what it wears)) into a 240 × 240 frame shown doubled. A game can add its own buttons, messages, a menu card and saved progress (`games_engine.h`). |
| `components/usb_webcam` | USB webcam mode (UVC camera and UAC2 microphone), taking USB over from ESP-Iris while it runs. |
| `components/board_mic` | Who has the board's one microphone: Swifty's speech or the webcam's USB microphone. |
| `components/mosaico_storage` | Mounts Vibe Mode's NAND volume read-write without ever formatting it. |
| `components/app_config` | Reads Vibe Mode's shared Wi-Fi settings. |
| `components/libsmb2` | libsmb2 6.0.0 (LGPL-2.1) for SMB shares. |
| `components/esp_driver_i2c` | ESP-IDF's I2C driver with a fix for the camera probe ([MOSAICO_PATCH.md](components/esp_driver_i2c/MOSAICO_PATCH.md)). |
| `third_party/glimdock` | Glimdock's firmware data layer (MIT). |
| `host/` | Desktop LVGL preview. |
| `tools/` | Configuration, private reader setup, photo download and quality checks. |

## Licence

Apache License 2.0 ([LICENSE](LICENSE)). Third-party parts keep their own
licences; see [NOTICE](NOTICE). In particular, firmware binaries link libsmb2
(LGPL-2.1-or-later) statically: this repository is its complete corresponding
source.
