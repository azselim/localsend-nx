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
- Installing packages while they're still being received, without saving them first. Quick Save still asks whether to
  install or save incoming packages.
- `.nsz` (compressed NSP) installs, decompressed as they arrive.
- `.xci` (game card image) installs, skipping the system update on the card.
- Package details in the incoming request: name and icon from the title ID in the file name, looked up on the console
  or online, and read from inside the package when sending from the "Receive via link" page.
- A redesigned "Receive via link" page: drag and drop, a list to review and remove files before sending, progress for
  each file with Cancel, and Download all for shared files.
- Game names, icons, types and versions on the browser page before sending.
- Choosing SD card, system memory or saving as files from the browser page, with the free space of each.
- Trusted browsers: scanning the QR code or choosing "Always accept" lets a browser send and install without a prompt.
- "What's new" after an update: the first launch of a new version shows its highlights once, and Settings shows them
  again. They're kept per version in `romfs/whatsnew.json`, in every language.

## Match the official app's layout

These already work, but are reached differently than in the official app.

- **Multiple recipients**: a send mode menu next to "Nearby devices" (Single recipient, Multiple recipients, Share via
  link), instead of marking devices with Y.
- **Share via link**: an entry in that send mode menu, instead of the "Share link" button on the selection card.
- **History**: a clock icon in the Receive tab's top corner, instead of the "History" pill.

## Planned

- **Switch 2 support**: run and transfer properly on the Switch 2, once homebrew can run on it.
- **Better UI**: a more polished look and smoother navigation across the app.

## Ideas

- `.xcz` (compressed game card image) installs.
- Package details for `.xci` files on the "Receive via link" page before accepting.

- Image previews in the incoming request dialog. Official senders don't include thumbnails before the request is
  accepted, so this needs a protocol extension.
- More translations. Run `tools/i18n_extract.py`, copy `romfs/lang/template.json` to `romfs/lang/<code>.json` and fill
  it in. Error messages coming from other devices and the network layer are still English.
