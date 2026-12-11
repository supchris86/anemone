# Anemone

A Jellyfin remote for Pebble, with hand-drawn art. Control Jellyfin Media Player on your PC, Jellyfin Web, Android
TV, phones and music players on **your own Jellyfin server** from your wrist: play and pause, skip, volume, and the
arrow keys for moving around Jellyfin's menus.

![Anemone](store/banner-720x320.png)

Anemone follows [Skipstone](https://github.com/Skipstone/Skipstone) (MIT), the classic Pebble remote for Plex, VLC,
XBMC and WDTV: a list of players, then a remote with a dark action bar and button sets you switch by holding
SELECT. Anemone's code and drawings are its own, written for Jellyfin.

## Screens

| Screen | What it shows |
| --- | --- |
| Players | Every player on your server that you can control, playing ones first: a drawing of what it is (computer, TV, phone, tablet, browser, speaker), its name, and what it's playing, with little bars when it plays |
| Remote | The player, what's on (a show's name with its season and episode, a film, or an album), Playing or Paused, how far in, the volume, and the button set in use |

The remote's buttons, in four sets. **Hold SELECT** to go to the next set:

| Set | UP | SELECT | DOWN | Hold UP | Hold DOWN |
| --- | --- | --- | --- | --- | --- |
| Playback | Back 10 s | Play / pause | Forward 30 s | Previous | Next |
| Volume | Louder | Mute | Quieter | | |
| Navigate | Up | OK | Down | Left | Right |
| Extras | Back | Home | Stop | | |

The back and forward steps can be changed in the settings (5 s to 2 minutes). Each press buzzes the watch briefly.

## Setting up

1. Install Anemone, then open its **Settings** in the Pebble phone app.
2. Enter your Jellyfin server's address (the one you open in a browser, with its port, usually
   `http://<server>:8096`), your Jellyfin username and your password, and tap **Connect**.
3. Start something in Jellyfin on your PC or TV, and pick it on the watch.

Anemone works with any Jellyfin server; nothing is hosted for it. The settings page is built into the app. The
phone signs in once with Jellyfin's own `/Users/AuthenticateByName` and keeps only the access token Jellyfin gives
it. Your password is never stored. Every request uses Jellyfin's standard
`Authorization: MediaBrowser Client="Anemone", Device="Pebble", … Token="…"` header. **Sign out** in the settings
ends the session on the server too.

Anemone talks to your server from your phone, so the phone must be able to reach it: on your home Wi-Fi with a local
address, or anywhere with an address you can reach from outside.

## How it works

- **Phone** (`src/pkjs/index.js`): lists players with `GET /Sessions?ControllableByUserId=…` (leaving out ones
  that can't be controlled), and sends `POST /Sessions/{id}/Playing/{PlayPause|Stop|NextTrack|PreviousTrack}`,
  `POST /Sessions/{id}/Playing/Seek?seekPositionTicks=…` and
  `POST /Sessions/{id}/Command/{VolumeUp|VolumeDown|ToggleMute|MoveUp|MoveDown|MoveLeft|MoveRight|Select|Back|GoHome}`.
  It checks the list every 5 seconds, and the player you're controlling every 2 seconds.
- **Watch** (`src/c/main.c`): the players list and the remote, with every picture drawn by hand (the anemone, the
  six kinds of player, the transport, volume and arrow controls), the time counted on between updates, and a
  short buzz for each press.

## Watches

Pebble and Pebble Steel (aplite), Pebble Time and Time Steel (basalt), Pebble Time Round (chalk), Pebble 2
(diorite), Pebble Time 2 (emery), Pebble 2 Duo (flint) and Pebble Round 2 (gabbro). Colour watches get Jellyfin's
violet and blue; black-and-white watches get the same drawings in black and white.

## Building

```sh
pebble build                     # build/anemone.pbw
pebble install --emulator basalt
AN_DEMO=1 pebble build           # made-up players, touring the screens (for screenshots)
```

Every push to `main` runs the **Build and screenshots** workflow: it builds Anemone, builds the demo copy, and puts
the .pbw and screenshots from every emulator on the `screens` branch.

## Screenshots

Pebble Time:

![Anemone on the Pebble Time](store/screenshots/basalt.png)

Pebble Steel:

![Anemone on the Pebble Steel](store/screenshots/aplite.png)

Pebble Time Round:

![Anemone on the Pebble Time Round](store/screenshots/chalk.png)

Pebble Time 2:

![Anemone on the Pebble Time 2](store/screenshots/emery.png)

Pebble Round 2:

![Anemone on the Pebble Round 2](store/screenshots/gabbro.png)

## Licence

GPL-3.0 (see `LICENSE`). Jellyfin is a trademark of the Jellyfin project; Anemone is not affiliated with it.
