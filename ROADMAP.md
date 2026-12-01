# Roadmap

## Planned

- **Favorites**: save devices, show them first on the Send tab, send to them even when discovery misses them.
- **Quick Save for favorites**: auto-accept only from favorite devices (the official app's "Favorites" Quick Save mode).
- **Better Album explorer**: a dedicated view locked to `sdmc:/Nintendo/Album` with thumbnails, grouped by date, without the generic file browser's ability to leave the Album.
- **Folder options**: choose the save folder with a folder picker, and optionally sort received files into subfolders (by sender or date).

## Missing compared to the official app

- History of received files (the official clock icon), with "open folder" and "delete history".
- Send to multiple recipients.
- Share via link / Receive via link (protocol section 5, the download API).
- Add a device by IP address (manual send target).
- Troubleshoot help and an empty-state hint on the Send tab.
- Encryption toggle (plain HTTP mode) and multicast address setting.
- "Discoverable" toggle so the Switch can send without being visible to others.

## Switch specific

- Files over 4 GB fail on FAT32 SD cards; split or warn before accepting.
- Keep transfers going while HOME is pressed or the console sleeps (currently they pause).
- Image previews in the incoming request dialog and the selection editor.
- Localization.
- On-device log viewer (the log is written to `sdmc:/switch/localsend-nx/log.txt`).

## Known issues

- Crashes when launched in application mode (through a game, or as an NSP forwarder from sphaira). Launching from the Album (applet mode) works.
