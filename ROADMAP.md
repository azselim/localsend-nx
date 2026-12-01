# Roadmap

## Done

- Folder option on the Send tab, with a folders-only browser.
- Save folder picker (with New folder) and optional per-sender or per-date subfolders for received files.
- Favorites: shown first on the Send tab and reachable even when discovery misses them.
- Quick Save with Off, Favorites and On, like the official app.
- Album explorer locked to `sdmc:/Nintendo/Album`, with thumbnails grouped by date.
- History of received files and messages, with "show in folder", remove and clear.
- Add a device by IP address, and a troubleshooting guide.
- Discoverable, Encryption (HTTPS) and multicast address settings.
- On-device log viewer.
- Send to several devices one after another.
- Share via link and receive from a browser, with QR codes (protocol section 5).
- Files over 4 GB on FAT32 SD cards (stored as concatenation files), and declining transfers that don't fit.
- Transfers keep running behind the HOME menu when launched as an application (applet mode is always suspended there),
  and the console stays awake during transfers.
- Image previews in the file browser, the selection editor and History.
- Translations: Spanish, French, German and Japanese, following the console language.
- Received `.nro` files offer to update the matching installed homebrew (by NACP title and author) or install it to
  `/switch/<title>/`.

## Match the official app's layout

These already work, but are reached differently than in the official app.

- **Multiple recipients**: a send mode menu next to "Nearby devices" (Single recipient, Multiple recipients, Share via
  link), instead of marking devices with Y.
- **Share via link**: an entry in that send mode menu, instead of the "Share link" button on the selection card.
- **Receive via link**: a "Receive via link" button under the device name on the Receive tab, instead of the
  "From a browser" pill in the corner.
- **History**: a clock icon in the Receive tab's top corner, instead of the "History" pill.

## Ideas

- Image previews in the incoming request dialog. Official senders don't include thumbnails before the request is
  accepted, so this needs a protocol extension.
- More translations. Run `tools/i18n_extract.py`, copy `romfs/lang/template.json` to `romfs/lang/<code>.json` and fill
  it in. Error messages coming from other devices and the network layer are still English.
