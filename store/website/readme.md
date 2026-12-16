# Glimdock for ESP-Mosaico

**Your homelab, your home and your own AI assistant, on one little screen.**

Glimdock turns the ESP-Mosaico into the screen you actually look at, on your
desk or on the wall. Glance at your servers, dim the lights, hold one key to
ask Swifty anything, dictate a note, or hand a task to your coding agents and
get the result back when it's done. It knows who's using it, keeps each
person's things apart, and talks only to the servers you choose.

## New in 1.4.0

- Swifty works with an **https:// model server**, publicly signed or with your
  own certificate.
- **Livelier games**: Ridge Rally hums through its gears and throws dust,
  spray and grit, and game sounds are louder and no longer cut each other off.
- Webcam fixes: the board no longer locks mid-session, and face ID works right
  after.

## New in 1.3.0

- **It knows you.** When the board locks, waking it looks for a known face and
  signs you straight back in, in the app you were using. Not recognised? Tap
  your profile for its PIN. Faces are recognised on the board and never leave
  it.
- **Your words as you speak.** Swifty and Notes show what you say while you're
  still saying it, with a speech server that sends its results as it goes.
- **Swifty remembers.** Each person's chats are kept on your NAS, named by
  topic, ready to reopen from the Chats list.
- **Your coding agents, on your desk.** Ask Swifty to give a
  [Paseo](https://paseo.sh) agent a task: a card follows its work step by step,
  and Swifty tells you the result, even if the board locked in the meantime.
- **The chat comes first.** In a conversation Swifty's bird tucks into the
  header and the chat gets the screen.
- Cyrillic and more symbols on every screen, a greeting by name on Home, and a
  long list of fixes (see the changelog).

## What's inside

- **Glimdock**: a homelab dashboard for a [Glimdock](https://github.com/gkostadinov/glimdock)
  collector: hosts, services, storage, sensors, printers, alerts and the Kordlet
  agent chat. In full mode it restarts, shuts down or starts the machines the
  collector allows, asking first.
- **Home**: a wall display for a self-hosted
  [Swifty Home](https://github.com/gkostadinov/swifty-home) hub: rooms, lights in
  colour or white, scenes, music, TV, switches, air conditioning, the 3D
  printer and the pet feeder, paired with a one-time display code. What it
  sees and controls is the hub's choice, per device and per person.
- **Swifty**: a voice and text assistant for any OpenAI-compatible model, with
  push-to-talk speech (your words show as you speak, with a speech server that
  sends them as it goes), optional web search, and tools to open apps and
  control the board (lights, IR TV remote, Interaction module). Hold the mic
  while it answers to add to your question. It keeps each profile's chats on
  your NAS, named by topic, to reopen from its Chats list; keeps notes, lists
  and schedules in its own folder there; and sets reminders that come up over
  any app with a chime. With [Paseo](https://paseo.sh), it gives your coding
  agents tasks (after a tap to confirm), follows their work step by step and
  tells you the result, even if the board locked meanwhile.
- **Notes**: dictate a note, and Swifty fixes misheard words, punctuation and
  paragraphs and gives it a title. Notes are saved as Markdown in Swifty's
  folder on your NAS, one folder per profile, so a computer or phone opens them
  too; the app lists, reads, renames, adds to and deletes them, those written
  elsewhere included. The words as heard stay at the end of each note, and a
  note made while the NAS was away waits on the board until it is back.
- **Camera** and **Gallery**: viewfinder, filters, photos and NAS sync for the
  camera module, which detects whether it faces front or rear. In the gallery,
  tap a photo to hide the controls, and double-tap or pinch to zoom.
- **Files**: the board's storage and SMB shares, with image and text previews.
- **Webcam**: the board as a **USB webcam** (1280 × 720 or 640 × 480 MJPEG,
  upright whichever way the board is held, with the flash as a light, plus its
  microphone). On a Mac, [MosaicoCam](https://github.com/gkostadinov/mosaico-cam)
  adds live filters and 4K upscaling and passes it on to FaceTime, Zoom and the
  like.
- **Interaction**: the Interaction module's buttons, motion and light sensors,
  LEDs and IR TV remote.
- **Tools** and **Calculator**: torch, spirit level and compass; a calculator.
- **Shortcuts**: small programs, like Shortcuts on a phone. Steps for Swifty
  Home, the TV remote, the board's lights, the VPN, photos and questions to
  Swifty; ifs, repeats and variables; started by a tap, a time, sunrise or
  sunset, a Home device, the Interaction module, or the camera seeing movement,
  someone, one person or a thing you describe. Made in the Shortcuts app, in
  Web settings' block editor, or by asking Swifty.
- **Profiles**: who uses the board. Each person gets their own apps, home
  screen, Swifty permissions and Swifty Home pairing; Guest is for everyone
  else. Sign in with a glance at the camera (recognised on the board, never
  sent anywhere) or a PIN; full mode unlocks the risky things. When the board
  locks, waking it looks for your face and signs you straight back in, where
  you left off; otherwise tap your profile for its PIN.
- **Games**: nine retro 3D games. **Ember Crypt**, a lantern-lit crawl through
  crypts; **Starbore**, a neon tunnel flyer; **Skyglide**, a glider over hills
  and lakes at golden hour; **Jellystorm**, a wave shooter; **Lunar Flip**,
  pinball; **Ridge Rally**, a gravel rally against the clock; **Tiltway**, a
  marble run over floating stones; **Grid Siege**, a tank battle in vector
  lines; **Echo Court**, a paddle duel down a neon tunnel. Play by touch, or
  tilt the board to steer, turn it to look around and shake it for each game's
  action. Best scores are kept.
- **VPN**: a WireGuard client that carries the board's traffic through your
  own server.
- **Settings**: **Wi-Fi** (pick a network, type its password on the board, or
  add a hidden one), profiles, weather, brightness, haptics, auto-rotate, the
  always-on display, the panel's corner radius, time zone, camera options and
  **Web settings**.

The apps sit on home screen pages you swipe between, with widgets (weather,
the clock, your lights, the next reminder) between them. Hold an icon to
rearrange them like on a phone: drag icons and widgets around and across pages,
hide the ones you don't use, and bring them back from Settings.

## Setting up

Glimdock installs next to Vibe Mode and starts on Vibe Mode's Wi-Fi; to use
another network, open **Settings > Wi-Fi** and pick it. Nothing points at
a server until you configure it: Glimdock needs your collector's address and
display token, Home a hub address and pairing code, and Swifty a model server
(speech and web search are optional). Without them, Camera, Gallery, Files,
Tools, Games and Glimdock's demo still work.

The easiest way to set everything: open **Settings**, switch on **Web settings**,
and open the address it shows on a phone or computer on the same network. Enter
the six-digit code from the board, then fill in the servers and keys. Saved keys
never leave the board (the page shows only whether each is set). The page is
plain HTTP on your network and turns itself off after 10 minutes unused, after 5
wrong codes and at every restart. A configuration tool in the source repository
does the same from a computer.

The tour video under Attachments shows the apps in motion.

## Privacy

The board only talks to the servers you configure. Web settings runs only while
you switch it on. Swifty's chats and notes are kept in its folder on your NAS
(never Guest's chats, never photos), so anyone who can read that share can read
them. With the time zone on
Automatic, it looks up its time zone from its public IP address at `ipapi.co`;
choose a time zone in Settings to turn that off.

## Source and links

Open source under the Apache License 2.0:
[github.com/gkostadinov/glimdock-mosaico](https://github.com/gkostadinov/glimdock-mosaico).

- Found a problem or have an idea? [Open an issue](https://github.com/gkostadinov/glimdock-mosaico/issues).
- [Glimdock](https://github.com/gkostadinov/glimdock): the homelab collector the Glimdock app reads.
- [Swifty Home](https://github.com/gkostadinov/swifty-home): the self-hosted smart-home hub the Home app shows.
- [MosaicoCam](https://github.com/gkostadinov/mosaico-cam): a macOS app for the board's USB webcam.
