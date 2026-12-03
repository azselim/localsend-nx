# Roadmap

## Done

- Folder option on the Send tab, with a folders-only browser.
- Save folder picker (with New folder) and optional per-sender or per-date subfolders for received files.
- Favorites: shown first on the Send tab and reachable even when discovery misses them.
- Quick Save and Quick Save for "Favorites" in Settings, like the official app.
- Album explorer locked to `sdmc:/Nintendo/Album`, with thumbnails grouped by date.
- History of received files and messages, with "show in folder", remove and clear.
- Add a device by IP address, and a troubleshooting guide.
- Discoverable, Encryption (HTTPS) and multicast address settings.
- On-device log viewer.
- Send to several devices one after another.
- Share via link and Receive via link, with QR codes (protocol section 5).
- Files over 4 GB on FAT32 SD cards (stored as concatenation files), and declining transfers that don't fit.
- Transfers keep running behind the HOME menu when launched as an application (applet mode is always suspended there),
  and the console stays awake during transfers.
- Image previews in the file browser, the selection editor and History.
- Translations: Spanish, French, German and Japanese, following the console language.
- Software update from GitHub releases in Settings, with an "update available" notification at launch.
- Received `.nro` files offer to update the matching installed homebrew (by NACP title and author) or install it to
  `/switch/<title>/`.
- `.nsp` installer (games, updates, DLC) to the SD card or system memory, also from History: every content meta in the
  package, SHA-256 checks, skipping what's already installed, asking before a downgrade, ignoring the required system
  version, and cleaning up after failures.

## Match the official app's layout

These already work, but are reached differently than in the official app.

- **Multiple recipients**: a send mode menu next to "Nearby devices" (Single recipient, Multiple recipients, Share via
  link), instead of marking devices with Y.
- **Share via link**: an entry in that send mode menu, instead of the "Share link" button on the selection card.
- **History**: a clock icon in the Receive tab's top corner, instead of the "History" pill.

## Ideas

- `.nsz` (compressed NSP) and `.xci` installs, and installing while the package is still being received.

- Image previews in the incoming request dialog. Official senders don't include thumbnails before the request is
  accepted, so this needs a protocol extension.
- More translations. Run `tools/i18n_extract.py`, copy `romfs/lang/template.json` to `romfs/lang/<code>.json` and fill
  it in. Error messages coming from other devices and the network layer are still English.
