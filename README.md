# BoingCast

**Your Amiga, on the big speakers.** BoingCast sends the Amiga's sound to
AirPlay 2 receivers on your home network: Apple TV, HomePod, a Mac, AirPlay 2
speakers.

<p>
  <img src="https://img.shields.io/badge/AmigaOS-3.0%2B-ff6600" alt="AmigaOS 3.0+">
  <img src="https://img.shields.io/badge/CPU-68020%2B-555555" alt="68020+">
  <img src="https://img.shields.io/badge/audio-AHI-3366aa" alt="AHI">
  <img src="https://img.shields.io/badge/codec-ALAC%20lossless-8a2be2" alt="ALAC lossless">
  <img src="https://img.shields.io/badge/license-Apache--2.0-3da639" alt="Apache-2.0">
</p>

BoingCast is a commodity that lives in the Workbench and has no window of its
own. A small speaker button sits in the screen's title bar. Click it, pick a
receiver, and whatever is playing on the Amiga plays there.

## Features

- **Any AHI program, unchanged.** BoingCast adds the audio mode "BoingCast:
  44.1 kHz 16 bit stereo". Point a player, a tracker or AHI's music unit at
  it, and the sound goes to the receiver.
- **Mirror mode.** Tick "Also play here" and the sound plays on the
  receiver and on the Amiga's own card (AmiGUS, Prelude, Toccata, Paula) at
  the same time, in step with the receiver or at once for headphones.
- **Right in the Workbench:**
  - The title-bar button shows the state at a glance: ready, connecting,
    streaming, error.
  - The popup lists the receivers, with a volume slider and Stop.
  - The same commands are in the Tools menu and on a hotkey.
  - There is an ARexx port for scripts.
  - If you like, an icon on the Workbench: drop a WAV file on it and it
    plays on the receiver.
- **Finds receivers by itself** over mDNS. On TCP/IP stacks without
  multicast, you add them by address.
- **Pairs once.** An Apple TV shows a code; you type it once and BoingCast
  remembers it. HomePod and Mac connect without a code.
- **Lossless.** It streams ALAC at 44.1 kHz, 16 bit, stereo, encrypted as
  AirPlay 2 requires.
- **Looks like your system.** It uses GadTools, the screen's font and pens.
  It fits classic 3.1, 3.2 on RTG and themed setups alike, and needs no MUI.
- **Fifteen languages:** English, Deutsch, Polski, Français, Español,
  Italiano, Suomi, Svenska, Dansk, Čeština, Slovenčina, Magyar, Русский,
  Ελληνικά, Türkçe.

## Requirements

| | |
|---|---|
| system | AmigaOS 3.0 or newer, AHI 4 or newer |
| CPU | 68020 or better. Streaming itself is light. A fast CPU (PiStorm, Vampire, a 68060) is recommended: HomePod and Mac do a large calculation at every connection, an Apple TV only once when it pairs |
| network | Ethernet or the PiStorm's network, about 180 KB/s. A plipbox is too slow |
| TCP/IP | any bsdsocket stack. Finding receivers automatically needs multicast, for example Roadshow |
| receivers | AirPlay 2: Apple TV (4th generation and later), HomePod, Mac, AirPlay 2 speakers |

AirPlay buffers about two seconds. That suits music and demos, but not
playing a game by ear.

### Slower Amigas

AirPlay 1 receivers need no encryption and no pairing, so a 68030 can feed
them: shairport-sync on a small Linux box, or older AirPlay speakers.
BoingCast recognises them by themselves; from the Shell, `AIRPLAY1` forces
it. A Raspberry Pi running shairport-sync can pass the sound on to a
HomePod or Apple TV with OwnTone.

## Installation

1. Unpack `BoingCast.lha` anywhere.
2. Double-click **Install**. It copies:
   - the commodity to `SYS:WBStartup` (start with every boot) or `SYS:Tools/Commodities`,
   - the AHI driver to `DEVS:AHI` and its mode file to `DEVS:AudioModes`,
   - the catalogs to `LOCALE:Catalogs`.
3. Start BoingCast, or reboot. The speaker button appears in the title bar.

To remove it, run **Install** again and choose *Remove*.

## Using it

1. Click the **speaker button** in the title bar and pick a receiver.
2. In a program, or in the AHI preferences for the music unit, choose the
   audio mode **BoingCast: 44.1 kHz 16 bit stereo**.
3. Play. Set the volume with the slider in the popup (or ARexx VOLUME).

The first time you pick an Apple TV, it shows a four-digit code. Type it into
the requester. BoingCast keeps the pairing in `ENVARC:BoingCast/`.

### Tooltypes

| tooltype | default | meaning |
|---|---|---|
| `CX_POPKEY` | `ctrl alt b` | hotkey for the popup |
| `CX_PRIORITY` | `0` | commodity priority |
| `BUTTON` | `YES` | `NO` hides the title-bar button |
| `RECEIVER` | | receiver to connect to at start; `LAST` for the last one |
| `LOCALUNIT` | | AHI unit for mirror mode |
| `LOCALDELAY` | `SYNC` | `SYNC` plays in step with the receiver, `DIRECT` at once |
| `APPICON` | `NO` | `YES` puts an icon on the Workbench: drop a WAV file on it to play it |

### ARexx

Port `BOINGCAST`:

```
LIST                 receivers found, one per line
CONNECT "Kitchen"    start streaming to a receiver
PLAY song.wav        stream a WAV file (44.1 kHz, 16 bit)
PIN 1234             the code an Apple TV shows
STOP                 stop streaming
VOLUME 60            volume 0-100
STATUS               idle, connecting, streaming or error, and the receiver
SHOW                 open the popup
ABOUT 3              open the About window (page 1-4)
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
loops where the time goes are hand-written 68k assembler: ChaCha20, Poly1305
and ALAC packing, with a separate path for the 68060, which has no 64-bit
multiply. Every assembler routine has a C twin checked against the same test
vectors.

## License

Apache License 2.0, see [LICENSE](LICENSE). (c) 2026 Andreas Wendorf.
Third-party parts, with their licences in [NOTICE](NOTICE): pyatv (MIT),
pair_ap (MIT), orlp/ed25519 (zlib), the poly1305-donna layout (public domain).

BoingCast contains no Apple code, keys, FairPlay or MFi material. It is made
for interoperability with your own devices.

BoingCast is not affiliated with, authorized or endorsed by Apple Inc.
AirPlay, Apple TV, HomePod, HomeKit and macOS are trademarks of Apple Inc.,
named only to describe compatibility. Amiga is a trademark of its respective
owner.
