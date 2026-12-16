# Changelog

## 1.4.0

Swifty talks to an https:// model server, and the games sound and look
livelier.

- **Swifty works with an https:// model server.** It failed at once with
  "Swifty's model server is unreachable." because the board never checked the
  server's certificate. A publicly signed server now works as it is; one with
  a private certificate takes it in the new **Model server certificate** field
  of Web settings (or `llm_ca` in `tools/mosaico-config.py`).
- **Ridge Rally** hums through four gears on the speaker, its dust billows and
  drifts, its puddles splash and its knocks throw chips.
- **Game sounds** are louder (still by Glimdock's volume) and mixed together,
  so an effect no longer cuts off the engine.
- Games can have their own buttons, short messages, a menu card and saved
  progress; a second finger on a game's button presses it instead of counting
  as a tap, the meters' names are brighter, and a few drawing helpers are
  faster for every game.
- Fixed: the board locked itself in the middle of a webcam session; face ID
  after a webcam session saw no picture, because the webcam kept the camera's
  memory.

## 1.3.0

The board recognises you when you come back, and Swifty listens live,
remembers your chats and follows your coding agents.

- **Swifty shows your words as you speak**, sentence by sentence, with a speech
  server that sends them as it goes (as Alibaba's DashScope does). Notes too.
- **Swifty keeps your chats**: each profile's in Swifty's folder on the NAS,
  back when you sign in or the board restarts, and only for you (never Guest's,
  never photos). The **Chats** button lists them, named by their topic; tap one
  to reopen it, or delete it. **New chat** keeps the one before.
- **Hold the mic while Swifty answers** to stop it and add to your question:
  a request said in parts stays one request, instead of a "Stopped." and a
  question it forgot.
- **Swifty follows your Paseo agents' work**: after it gives one a task, a card
  shows the agent's steps as it goes, and Swifty tells you the result when it
  is done. It keeps following while the board is locked, showing nothing to
  whoever is at it, and the result waits for you to sign in. "My agent" means
  your Paseo agents; a guest is told to sign in.
- **Cyrillic** (Bulgarian, Russian, Ukrainian), the euro sign and a few more
  symbols on every screen, instead of boxes.
- **A new chat when you come back**: opening Swifty (or holding the AI key)
  after a few quiet minutes starts afresh; the chat before waits in Chats. A
  followed agent's card and result stay in the chat you asked from, and a note
  you can tap takes you there.
- **Home greets you**: "Good evening, Alex", with the date below, or what
  needs attention (a device that isn't reporting) in amber.
- **A lock screen that knows you**: when the board locks (and at start) it
  asks who's using it, and waking it looks for a known face for a few seconds
  and signs that person straight in, back in the app they were using. Not
  recognised: tap your profile for its PIN pad, or Guest. No more picking a
  profile and then signing in.
- **The chat comes first**: in a conversation Swifty's bird moves into the
  row of buttons and the chat starts right under it.
- Swifty takes a photo only when asked to look, and reads a spoken request
  that came out misheard together with what was said before.
- Fixed: face ID's picture was upside down with the board turned sideways when
  the camera had guessed it faced away (a face sign-in now corrects the
  guess); scrolling with the board turned sideways broke text into pieces that
  moved apart; switching to another Wi-Fi network could leave the board stuck on
  the old one; Bulgarian web search results made every later Swifty reply fail; a
  shortcut's question to a thinking model came back empty; a dictated note
  added to one that was gone; the avatar's initial, the sign-in badge and the
  alert count sat off their circles' centres.

- **Notes**: a new app for dictated notes. Tap the mic or hold the AI key and
  speak; Swifty tidies the words (misheard words, punctuation, paragraphs),
  gives the note a title and saves it as Markdown in its folder on the NAS,
  under Notes and each profile's own folder. Read, rename, add more by voice
  and delete notes on the board, or open them on a computer or phone. If
  Swifty can't be reached the note is kept as heard; without the NAS it waits
  on the board and moves over later.
- **Profiles**: who uses the board and what each may do. Each profile has its
  apps (hidden, read-only or full), what Swifty may do for it and whether it may
  change the network or the profiles; Guest is what the board shows when nobody
  is signed in. Sign in with a glance at the camera, or the PIN when the face
  isn't recognised; full mode, for the risky things, needs both set up. A face
  is added in three poses, plus another look with glasses or a hat if you
  like; faces are recognised on the board by the camera module and never leave
  it. Each profile has its own home screen, and can pair with Swifty Home as a
  display of its own (one hub address for the board, just a code each), so the
  hub can share devices with each person differently. Until a profile exists,
  nothing changes.
- **Machine control**: in full mode, Glimdock restarts, shuts down or starts
  the machines your collector allows, asking first; every action is audited.
- **Widgets** move like icons, on any page, in two sizes, from a widget
  gallery. New ones: **weather** (Open-Meteo, for the network's location or a
  place you set), the date, the next reminder and the network.
- **Shortcuts** became small programs: if / else, repeats, variables, waits and
  messages, started by a tap, a time, every few minutes, sunrise or sunset, the
  Interaction module's motion or buttons, or a Home device. Web settings has a
  block editor with a dry run, and Swifty writes them for you.
- **Swifty**: dictations of up to five minutes that carry on through a dropped
  connection, errors that say what went wrong (the server's address, a timeout,
  a stalled handshake), Paseo agents (read, message, start, schedules), and a
  developer mode for profiles allowed it.
- **Home**: feeding the pet, the litter box's clean cycle, the TV's power and
  Movie work again; switches, air conditioning (power, temperature, mode, fan),
  the 3D printer and other devices the hub lists.
- **Games**: Skyglide and Ridge Rally get harder stage by stage, with real ways
  to lose: lift to keep up, spires, crosswinds and downdrafts in the air; a
  clock that tightens, puddles, rocks, logs and damage on the road.
- **Three new games**, nine in all. **Tiltway**: roll a glass marble along
  floating stone tiles at dusk, gate to gate against the clock, over ramps,
  bridges, gaps to hop, crumbling tiles, ice, boost pads, bumpers and moving
  platforms; the world leans as you tilt. **Grid Siege**: a tank battle in
  glowing vector lines, rival tanks on the radar from every side, blocks for
  cover, skimmers and darts later on; turn the board to turn the tank.
  **Echo Court**: a paddle duel down a neon tunnel; move or twist the board as
  you hit to curve the ball past a rival that gets quicker every stage.
- **VPN**: a 1280-byte tunnel by default (phone hotspots dropped bigger
  packets), split tunnels use their DNS, and Web settings shows the tunnel
  address.
- **The AI key is Back** on the home screen: it closes Wi-Fi, the shortcuts'
  sheet, editing and Settings one step at a time.
- **Shortcuts app** on the home screen (it was only in the hidden apps' sheet),
  and new steps and starts: the **VPN** on or off, **photos**, **ask Swifty**
  (about a photo, too), and **the camera** as a start or a check: movement,
  anyone, someone it knows or doesn't, one person, or a thing in words, which
  Swifty decides from a photo. Ready-made ones under **More** on the board.
- **Lights**: **white** (warm, neutral, cool) next to the colours, where the hub
  can set it, and the colours show for a light that is white just now.
- **Home** follows the hub's sharing per person and per display, and switches
  the hub's own integrations where the owner allows it (Trinity mode, with a
  tap to confirm), waiting up to three minutes for a slow one to finish.

Earlier versions: [the full changelog](https://github.com/gkostadinov/glimdock-mosaico/blob/main/CHANGELOG.md).
