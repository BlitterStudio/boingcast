<p align="center">
  <img src=".github/assets/boingcast-icon.png" width="144" height="144" alt="BoingCast icon: a checkered ball sending rings">
</p>

<h1 align="center">BoingCast</h1>

<p align="center">Sends the Amiga's sound to AirPlay 2 and Google Cast receivers on your home network:<br>
Apple TV, HomePod, a Mac, AirPlay 2 speakers, Chromecast and Google TV.</p>

<p align="center">
  <img src="https://img.shields.io/badge/version-1.0.0-ff6600" alt="version 1.0.0">
  <img src="https://img.shields.io/badge/AmigaOS-3.0%2B-ff6600" alt="AmigaOS 3.0+">
  <img src="https://img.shields.io/badge/CPU-68020%2B-555555" alt="68020+">
  <img src="https://img.shields.io/badge/audio-AHI-3366aa" alt="AHI">
  <img src="https://img.shields.io/badge/codec-ALAC%20lossless-8a2be2" alt="ALAC lossless">
  <img src="https://img.shields.io/badge/license-Apache--2.0-3da639" alt="Apache-2.0">
</p>

BoingCast is a commodity. It lives in the Workbench: a small ball sits in
the screen's title bar and shows at a glance whether it is ready,
connecting or streaming. Click it, pick a receiver, and whatever an AHI
program plays comes out of that receiver.

<p align="center">
  <img src=".github/assets/shot-hippoplayer.png" width="749" alt="HippoPlayer plays a module through the BoingCast AHI mode; the BoingCast window next to it streams to an Apple TV">
  <br><sub>HippoPlayer and BoingCast on an A1200 under AmiKit, streaming to an Apple TV.</sub>
</p>

## What you can do with it

- **Amiga music in the living room.** HippoPlayer, Eagleplayer, a tracker
  or a demo plays through the hi-fi on the Apple TV or a HomePod, lossless.
- **Amiga sound in your AirPods.** Pair your AirPods with the Apple TV
  (on the Apple TV: Settings, Remotes and Devices, Bluetooth). Then send
  BoingCast to the Apple TV, and the Amiga plays in your ears while you sit
  at the machine, without a cable and without waking anyone.

  <img src=".github/assets/usecase-airpods.png" width="800" alt="Amiga, BoingCast, AirPlay 2 to the Apple TV, Bluetooth to the AirPods">
- **Amiga sound on the TV.** A Chromecast, or a Google TV / Android TV
  with Chromecast built in, plays it over Google Cast. No pairing; the TV
  shows the BoingCast picture while the Amiga plays.

  <img src=".github/assets/shot-cast.png" width="442" alt="The BoingCast window streaming to a Google Cast receiver">
  <img src=".github/assets/googlecast-tv-illustration.png" width="560" alt="Illustration: a TV shows Google's Default Media Receiver with the BoingCast picture and 'Amiga is playing'">
  <br><sub>Casting to a Google TV (TV: illustration).</sub>
- **The same moment in two rooms.** Mirror mode plays on the receiver and on
  the Amiga's own sound at once, in step: through any AHI card, or directly
  on an AmiGUS. A fine-tuning slider (-500..+1000 ms, heard while you move
  it) matches the two rooms by ear.

  <img src=".github/assets/usecase-mirror.png" width="800" alt="BoingCast sends one mix to an AirPlay 2 receiver in another room and, delayed to match, to the Amiga's own output">
- **A file from the Workbench.** Drop a WAV file on the BoingCast icon, or
  use *Playback > Play file...*.

## Features

<p align="center">
  <img src=".github/assets/shot-settings.png" width="481" alt="The BoingCast settings window">
  <img src=".github/assets/shot-about.png" width="480" alt="The BoingCast About window">
</p>

- **Any AHI program, unchanged.** BoingCast adds the audio mode "BoingCast:
  44.1 kHz 16 bit stereo" (and a 22 kHz one for slow machines). Point a
  player, a tracker or AHI's music unit at it.
- **A real Workbench window.** Resizable, with a two-column receiver list
  (name and kind, paired or not), Connect, Disconnect, Search, Add, the
  volume and a status line. Everything is also in the menus, with Amiga-key
  shortcuts.
- **Settings without tooltypes.** Connect to the last receiver at start,
  the title-bar button, the Workbench icon, the hotkey, the sound card for
  mirror mode (listed by name, or the AmiGUS directly), its timing and fine
  tuning, Save / Use / Cancel.
- **Finds receivers by itself** over mDNS: AirPlay and Google Cast. The
  window searches when it opens and once a minute while it is open and
  idle; *Search* looks at once. On TCP/IP
  stacks without multicast, you add them by address.
- **Pairs once.** An Apple TV shows a code; you type it once and BoingCast
  remembers it. A HomePod connects without a code, and so does a Mac
  whose AirPlay Receiver allows anyone on the same network (it may ask on
  its screen to accept the connection; set to "Current User" or with a
  password, it asks for a code). Google Cast receivers need no pairing.
  *Forget pairing* in the menu starts over.
- **Song title on the TV.** Over Google Cast, the TV shows the name of the
  WAV file, a text set over ARexx or, if you switch it on, HippoPlayer's
  module name. It is set when the connection starts.
- **Notices when the receiver goes away**, for example an Apple TV that
  went to sleep, and offers to connect again.
- **Lossless.** ALAC at 44.1 kHz, 16 bit, stereo, encrypted as AirPlay 2
  requires.
- **Plain Workbench look.** GadTools with the screen's font and pens; no
  MUI needed.
- **Fifteen languages** (the translations are drafts, corrections are
  welcome): English, Deutsch, Polski, Français, Español,
  Italiano, Suomi, Svenska, Dansk, Čeština, Slovenčina, Magyar, Русский,
  Ελληνικά, Türkçe.
- **ARexx port** for scripts.

## Requirements

| | |
|---|---|
| system | AmigaOS 3.0 or newer, AHI 4 or newer |
| CPU | 68020 or better; AirPlay 2 needs a fast one, because every packet is encrypted and HomePod and Mac need a large calculation at each connection. An Apple TV needs that once, when it pairs. On an A1200 with PiStorm32 Lite (Emu68), BoingCast took about 4 % of the CPU while it played a WAV file to an Apple TV, and the driver of the Pi's WiFi about 28 %. A 14 MHz 68020 is too slow for an AirPlay 2 stream. There are no measurements on a real 68030, 68040 or 68060 |
| PowerPC | optional: a BlizzardPPC or CyberStorm PPC with WarpOS takes over the pairing and, where it pays off, the encryption |
| network | Ethernet or WiFi, about 180 KB/s. A plipbox is too slow |
| TCP/IP | any bsdsocket stack. Finding receivers automatically needs multicast, for example Roadshow |
| receivers | AirPlay 2: Apple TV (4th generation and later), HomePod, Mac (macOS AirPlay Receiver), AirPlay 2 speakers. AirPlay 1 receivers. Google Cast: Chromecast, Google TV, Android TV with Chromecast built in |

AirPlay buffers about two seconds. That suits music and demos, but not
playing a game by ear.

The AirPlay part is a port of
[airplay2-sender-cpp](https://github.com/akustikrausch/airplay2-sender-cpp),
which was tested against Apple TV 4K, HomePod and macOS receivers. BoingCast
itself has run on an A1200 with an Apple TV 4K, the macOS receiver and a
Google TV.

### Slower Amigas

AirPlay 1 receivers (for example shairport-sync on a small Linux box, or
older AirPlay speakers) need no pairing calculation, and Google Cast needs
no pairing: one X25519 key exchange for its TLS control channel, and the
sound itself goes out unencrypted over HTTP, without ALAC packing. On a
68020 or 68030, use Google Cast or AirPlay 1. BoingCast recognises the kind of each receiver by itself.

### PowerPC cards (WarpOS)

On a Phase 5 BlizzardPPC or CyberStorm PPC with WarpOS (powerpc.library 14
or newer), BoingCast hands the heavy calculations to the PowerPC: the SRP
pairing of HomePod and Mac, X25519 and Ed25519 of every connection, and the
ChaCha20-Poly1305 of the stream when the PowerPC is faster at it than the
68k, the trip there and back included (measured at start). BoingCast stays a
68k program; the PowerPC code is the file `BoingCast.ppc` next to it. Each
PowerPC calculation must give known results before it is used. It has
run in WinUAE's emulation of a BlizzardPPC only; real cards have not been
measured yet.
`SetEnv BoingCast/NoPPC 1` switches it off.

## Installation

1. Unpack `BoingCast.lha` anywhere.
2. Double-click **Install**. It asks whether BoingCast should start with
   every boot and copies:
   - the commodity to `SYS:WBStartup` or `SYS:Tools/Commodities`,
   - the AHI driver to `DEVS:AHI` and its mode file to `DEVS:AudioModes`,
   - the catalogs to `LOCALE:Catalogs` and the manual to `HELP:`,
   - with WarpOS, `BoingCast.ppc` next to the commodity.
3. Start BoingCast. The ball appears in the title bar.

To remove it, run **Install** again and choose *Remove*.

## Using it

<p align="center">
  <img src=".github/assets/shot-protracker-desktop.png" width="960" alt="The AmiKit Workbench on an A1200: ProTracker 4.1 plays a module through the BoingCast AHI mode, the BoingCast window next to it streams to an Apple TV">
  <br><sub>ProTracker 4.1 playing through BoingCast to an Apple TV, on an A1200 with AmiKit.</sub>
</p>

1. Click the **ball** in the title bar. Double-click a receiver.
2. Set your player to AHI and the audio mode **BoingCast: 44.1 kHz 16 bit
   stereo** (or set AHI's music unit to it).
3. Play.

The first time you pick an Apple TV, it shows a four-digit code. Type it into
the requester. BoingCast keeps the pairing in `ENVARC:BoingCast/`.

A Mac may ask on its screen whether to accept the connection; click
*Accept* there. BoingCast waits 30 seconds for that. A receiver that was switched on later appears
with the next search (*Search*, or by itself within a minute).

### Example: HippoPlayer

In HippoPlayer's preferences:

- *AHI*: switch AHI on, choose the mode **BoingCast: 44.1 kHz 16 bit
  stereo**, mixing 44.1 kHz, and disable the non-AHI replayers.
- *PS3M*: if you have an AmiGUS, set "Use AmiGUS hardware mixer" to *No*;
  otherwise HippoPlayer plays straight to the card and past AHI.

Save, connect BoingCast to a receiver, and play a module.

### Tooltypes

All of these but `TITLE` are also in the settings window; tooltypes give the defaults.

| tooltype | default | meaning |
|---|---|---|
| `CX_POPKEY` | `ctrl alt b` | hotkey for the window |
| `CX_PRIORITY` | `0` | commodity priority |
| `BUTTON` | `YES` | `NO` hides the title-bar button |
| `RECEIVER` | | receiver to connect to at start; `LAST` for the last one |
| `LOCALUNIT` | | AHI unit for mirror mode, or `AMIGUS` for the AmiGUS directly |
| `LOCALDELAY` | `SYNC` | `SYNC` plays in step with the receiver, `DIRECT` at once |
| `LOCALOFFSET` | `0` | fine tuning of the local delay in ms, -500..1000 |
| `TITLE` | `YES` | `NO` sends no song titles to Google Cast receivers; `HIPPO` also asks HippoPlayer for its module name (off by default: an ARexx command can cost HippoPlayer its font setting) |
| `APPICON` | `NO` | `YES` puts an icon on the Workbench: drop a WAV file on it to play it |

### ARexx

Port `BOINGCAST`:

```
LIST                 receivers found, one per line
CONNECT "Kitchen"    start streaming to a receiver
PLAY song.wav        stream a WAV file (44.1 kHz, 16 bit)
PIN 1234             the code an Apple TV shows
STOP                 stop streaming
VOLUME 60            volume 0-100 (without a number: the current one)
TITLE "My song"      title on the TV, from the next Google Cast connection
MIRROR ON            mirror mode on or off
MIRROR DELAY 120     fine tuning of mirror mode in ms (-500..1000)
STATUS               idle, connecting, streaming or error, and the receiver
INFO                 everything at once, one key=value per line
VERSION              the version number
SHOW                 open the window
SETTINGS             open the settings
ABOUT 3              open the About window (page 1-4)
HELP Mirror          open the manual (at a page)
QUIT                 end BoingCast
```

### From the Shell

```
BoingCast "Living Room" Music:demo.wav
```

## How it works

AirPlay 2 realtime audio follows a fixed recipe:

- HomeKit pairing (SRP-6a 3072 bit, X25519, Ed25519),
- an encrypted RTSP control channel and an event channel that keeps the
  session alive,
- ALAC packets of 352 frames, about 125 a second, each sealed with
  ChaCha20-Poly1305.

BoingCast carries this recipe in C99 to the Amiga. It is a port of
[airplay2-sender-cpp](https://github.com/akustikrausch/airplay2-sender-cpp),
the author's own AirPlay 2 sender, tested against real Apple TV 4K, HomePod
and macOS receivers. The
loops where the time goes are hand-written 68k assembler: ChaCha20, Poly1305,
the field arithmetic of X25519 and Ed25519, and the big-number
multiplication of SRP, with a separate path for the 68060, which has no 64-bit
multiply. Every assembler routine has a C twin checked against the same test
vectors. On a PowerPC card under WarpOS, the same C code, built with a
PowerPC gcc into `BoingCast.ppc`, runs on the PowerPC (`src/crypto/ppc`);
`make test-ppc` runs that block under qemu-ppc against the C reference.

Google Cast takes another road. BoingCast talks CASTV2 to the receiver over
TLS, starts Google's Default Media Receiver and points it at a small HTTP
server on the Amiga, which serves the sound as an endless 44.1 kHz 16-bit
WAV stream, paced to the Amiga's clock, together with the cover picture.

## Donate

BoingCast is free. If you like it, you can support its author:
[paypal.me/akustikrausch](https://paypal.me/akustikrausch). The same link is
in the program under *Project > Donate...*.

## License

Apache License 2.0, see [LICENSE](LICENSE). (c) 2026 Andreas Wendorf (Akustikrausch).
Third-party parts, with their licences in [NOTICE](NOTICE): pyatv (MIT),
pair_ap (MIT), orlp/ed25519 (zlib), the poly1305-donna layout (public domain).

BoingCast contains no Apple code, keys, FairPlay or MFi material. It is made
for interoperability with your own devices.

BoingCast is not affiliated with, authorized or endorsed by Apple Inc. or
Google LLC. AirPlay, Apple TV, HomePod, HomeKit and macOS are trademarks of
Apple Inc.; Google Cast, Chromecast, Google TV and Android TV are trademarks
of Google LLC. They are named only to describe compatibility. Amiga is a
trademark of its respective owner.
