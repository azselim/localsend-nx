<p align="center">
  <img src="romfs/logo.png" width="112" alt="LocalSend NX logo">
</p>

<h1 align="center">LocalSend NX</h1>

<p align="center">
  <b>Send files and text between your Nintendo Switch and your other devices, over your own Wi-Fi.</b><br>
  An unofficial, native <a href="https://localsend.org">LocalSend</a> client for Switch homebrew.
</p>

<p align="center">
  <img alt="Platform: Nintendo Switch homebrew" src="https://img.shields.io/badge/platform-Switch%20homebrew-e60012">
  <img alt="LocalSend protocol v2.1" src="https://img.shields.io/badge/LocalSend%20protocol-v2.1-4fd1bf">
  <img alt="Version 0.4.0" src="https://img.shields.io/badge/version-0.4.0-555">
  <img alt="License: Apache 2.0" src="https://img.shields.io/badge/license-Apache%202.0-blue">
  <img alt="Unofficial" src="https://img.shields.io/badge/status-unofficial-orange">
</p>

<p align="center">
  <img src="docs/screenshots/receive.png" width="49%" alt="Receive tab">
  <img src="docs/screenshots/send.png" width="49%" alt="Send tab">
</p>

> [!IMPORTANT]
> **LocalSend NX is an unofficial project.** It is not made, affiliated with, or endorsed by the LocalSend
> team or by Nintendo. It speaks the open [LocalSend protocol](https://github.com/localsend/protocol), so it works
> with the official LocalSend apps, but please don't report LocalSend NX issues to the LocalSend project. Report them
> [here](https://github.com/azselim/localsend-nx/issues).

## What is this?

[LocalSend](https://localsend.org) is a free, open-source AirDrop alternative for Windows, macOS, Linux, Android and
iOS. Devices on the same network find each other and transfer files directly, with no internet, account or cloud
involved.

LocalSend NX brings that to a Switch running homebrew. Get screenshots and clips off the console in a few
button presses, drop a homebrew `.nro` onto the SD card from your phone, or send a Wi-Fi password to your laptop.
It's written in C++ against libnx, renders its own UI, and is meant to look and feel like the official app.

## Features

**Works with the official apps**
- Finds and is found by LocalSend on phones and computers (multicast discovery, plus a network scan for Wi-Fi that
  blocks it).
- Sends and receives files, whole folders and text messages, over HTTPS with certificate fingerprints, like the
  official apps.
- Quick Save (for everyone or just favorites) and an optional PIN for incoming transfers.

**Made for the Switch**
- **Album browser**: your screenshots and videos with thumbnails, grouped by day. Pick single captures or a whole day.
- **File browser** for the whole SD card, with image previews.
- **Favorites** stay on top and can be reached even when discovery misses them. You can also add a device by IP.
- **Send to several devices** in one go.
- **Large files**: files over 4 GB are received correctly even on FAT32 SD cards. Transfers that won't fit are
  declined up front.
- **Keeps going in the background** behind the HOME menu (when launched as an application), and keeps the console
  awake during transfers.
- **Updates from GitHub**: Settings > About > Software update downloads and installs the latest release, and a
  notification tells you when one is out.
- **Install and update homebrew**: send it any `.nro` and it offers to update the matching app on your SD card
  (LocalSend NX included) or install it to `/switch/` if you don't have it yet.
- **Install `.nsp`, `.nsz` and `.xci` packages**: a received package (game, update or DLC) installs straight from the
  network to the SD card or system memory as it arrives, without saving the package first, and shows up on the HOME
  menu. Compressed `.nsz` packages are decompressed on the fly, and game card images (`.xci`) are converted to installed
  content, skipping the system update they carry. Every file is checked against its SHA-256 hash, a newer installed
  version isn't replaced without asking, and a failed install leaves nothing behind. Needs custom firmware with
  signature patches for most packages. Compressed game card images (`.xcz`) aren't supported.
- **Package details before you accept**: the game's name and icon come from the title ID in the file name, looked up
  on the console or online. When the name has no title ID, they appear once it starts installing. Sending from the
  "Receive via link" page shows them before you accept, since the page reads them from inside the package, including
  the name and icon of homebrew forwarders. The LocalSend apps can't do this.

**No app on the other side? Use a browser**
- **Share via link**: shows a QR code. Anyone on your Wi-Fi opens it in a browser and downloads, after you allow them.
- **Receive via link**: phones and computers upload files from a web page. Drop files on it, check the list (games
  show their name, icon and version), remove what you don't want, and choose whether games install to the SD card or
  system memory, or are saved as files, right from the browser.
- **Trusted browsers**: a browser that scans the QR code on the Switch is trusted, and so is one you choose "Always
  accept" for. Trusted browsers send and install without a prompt on the Switch, which helps when it's docked across
  the room, and can download shared files right away. Settings → Trusted browsers lists them and forgets one or all of them. Trust is kept in a
  cookie for the Switch's address, so a browser is asked about again if the Switch gets a new IP address.

**Also**
- History of received files and messages.
- English, Español, Français, Deutsch and 日本語, following the console language.
- Touch screen and controller support throughout.

## Screenshots

| | |
|:-:|:-:|
| <img src="docs/screenshots/incoming.png" alt="Incoming request"><br>Accept or decline incoming files | <img src="docs/screenshots/receiving.png" alt="Receiving files"><br>Per-file progress and speed |
| <img src="docs/screenshots/album.png" alt="Album browser"><br>Album browser with thumbnails | <img src="docs/screenshots/share-link.png" alt="Share via link"><br>Share via link with a QR code |
| <img src="docs/screenshots/history.png" alt="History"><br>History of everything received | <img src="docs/screenshots/settings.png" alt="Settings"><br>Settings grouped like the official app |
| <img src="docs/screenshots/japanese.png" alt="Japanese UI"><br>Follows the console language | <img src="docs/screenshots/web.png" width="300" alt="Browser page"><br>The page browsers see |

## Install

You need a Switch that can run homebrew (Atmosphère with the Homebrew Menu).

1. Download `localsend-nx.nro` from [Releases](https://github.com/azselim/localsend-nx/releases), or
   [build it yourself](#building).
2. Copy it to `sdmc:/switch/` on your SD card.
3. Open the Homebrew Menu and launch **LocalSend NX**.

Already have it? Send a newer `.nro` to the Switch with LocalSend and it'll offer to update itself.

> [!TIP]
> Launching the Homebrew Menu from a game or title (hold R while starting one) gives homebrew more memory and lets
> transfers continue while the HOME menu is open. From the Album applet it works too, but pauses behind HOME.

## Using it

- **Receive**: open the app. Your Switch shows up in LocalSend on your other devices under its name (like
  "Mystic Pineapple"). Accept the request and files land in `sdmc:/LocalSend/` (configurable in Settings).
- **Send**: go to the Send tab, pick File, Folder, Text or Album, then choose a device. Press Y to mark more devices
  and send to all of them.
- **Can't see a device?** Make sure both are on the same Wi-Fi (guest networks often isolate devices), press Y to
  refresh, or press − to add it by IP address. Settings → Help finding devices has more.

| Button | Does |
|---|---|
| D-pad / left stick | Move around |
| A / B | Select / Back |
| X, Y, − | Shortcuts shown in the bar at the bottom |
| L / R | Jump a page in long lists |
| + | Exit |

The app keeps its settings, certificate and history in `sdmc:/switch/localsend-nx/`.

## Building

You need [devkitPro](https://devkitpro.org/wiki/Getting_Started) with the Switch toolchain and these packages:

```sh
dkp-pacman -S switch-dev switch-freetype switch-libpng switch-libjpeg-turbo switch-bzip2 switch-zlib
```

Then:

```sh
git clone https://github.com/azselim/localsend-nx.git
cd localsend-nx
make            # downloads Mbed TLS on the first run, then builds localsend-nx.nro
```

### Desktop build for development

The core and UI also build natively on macOS, which makes testing much faster than copying
`.nro` files around:

```sh
brew install freetype libpng jpeg-turbo
make -f Makefile.host
./build-host/localsend-cli serve                    # a headless LocalSend peer
./build-host/localsend-ui build-host/screens        # renders the UI screenshots used above
```

### Translating

UI strings live in `romfs/lang/<code>.json`, keyed by their English text. To add a language, run
`tools/i18n_extract.py`, copy `romfs/lang/template.json` to your language code (`it.json`, `ko.json`, ...), fill it
in, and open a pull request.

## How it works

- **Protocol**: LocalSend v2.1. Multicast UDP on `224.0.0.167:53317` for discovery, a REST API over HTTPS for
  transfers, and the download API for Share via link. See [localsend/protocol](https://github.com/localsend/protocol).
- **Security**: a self-signed certificate is generated on first launch, and its SHA-256 fingerprint identifies the
  Switch to other devices. TLS is [Mbed TLS](https://github.com/Mbed-TLS/mbedtls).
- **UI**: a software renderer straight into the framebuffer, FreeType with the Switch's system fonts, and
  libjpeg-turbo for fast Album thumbnails.

`source/core` has the protocol, networking and transfers, `source/ui` the interface, and `source/switch` and
`source/host` the platform layers.

## Roadmap

See [ROADMAP.md](ROADMAP.md) for what's next and [CHANGELOG.md](CHANGELOG.md) for what changed in each release. Ideas and pull requests are welcome.

## Credits

- [LocalSend](https://github.com/localsend/localsend) by Tien Do Nam and contributors, for the protocol, the design
  this app follows, and the logo (Apache 2.0). "LocalSend" is a trademark of its owner.
- [devkitPro](https://devkitpro.org) and [libnx](https://github.com/switchbrew/libnx).
- [nsz](https://github.com/nicoboss/nsz), whose format compressed `.nsz` packages use.
- [Mbed TLS](https://github.com/Mbed-TLS/mbedtls), [Zstandard](https://github.com/facebook/zstd), [FreeType](https://freetype.org),
  [libjpeg-turbo](https://libjpeg-turbo.org) and [libpng](http://www.libpng.org).

## License

LocalSend NX is licensed under the [Apache License 2.0](LICENSE). Third-party notices are in [NOTICE](NOTICE).

Made by [azselim](https://github.com/azselim).
