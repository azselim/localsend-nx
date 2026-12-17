# Changelog

## 0.4.0 (2026-12-15)

### New

- **Install `.nsz` and `.xci`.** Compressed packages are decompressed as they arrive, and game card images install
  like any other package, skipping the system update the card carries. Both install straight from the network, like
  `.nsp`.
- **A new browser page for "Receive via link".** Drop files on it, check the list and remove what you don't want
  before sending. Each file shows its own progress and a transfer can be canceled. Shared files can be downloaded all
  at once.
- **Game details in the browser.** Games show their name, icon, type and version on the page before you send them.
  The Switch's request shows them before you accept, too, including for homebrew forwarders.
- **Choose where games install from the browser.** SD card or system memory, with the free space of each, or save them
  as files. The choice is remembered, and the Switch then only asks to accept.
- **Trusted browsers.** A browser that scans the QR code on the Switch is trusted, and so is one you choose "Always
  accept" for. Trusted browsers send and install without a prompt and can download shared files right away. Settings
  > Receive > Trusted browsers lists them with when each last sent files, and forgets one or all of them.
- **What's new.** The first launch after an update shows what changed, and Settings > About > What's new shows it again.

### Changed

- `.nsp` files are called app packages rather than game packages, since they can also hold updates, DLC and homebrew.

## 0.3.1 (2026-12-09)

### Fixed

- Receiving a file of 4 GB or more no longer freezes the app after accepting it.
- With the debug log on, the previous run's log is kept as `log.old.txt`, so a crash or freeze can still be reported
  after reopening the app.

## 0.3.0 (2026-12-09)

### New

- **Install game packages as they arrive.** When someone sends you an `.nsp`, you can install it straight from the
  network instead of saving it first, so it no longer needs room on the SD card for both the package and the installed
  game, and installing finishes when the transfer does. Choose SD card or system memory before it starts; the prompt
  shows how much space is free on each. If you'd rather keep the file, pick Save file.
- When a transfer has other files besides packages, accept it as usual, then choose whether its packages are installed
  or saved.
- Package names are read loosely: the title id and version are found in most naming styles (brackets, underscores,
  spaces). If the name has no title id, the full file name is shown and the game's details appear once it starts
  installing. The file name is always shown beneath the game's details.
- **Look up game info online.** Packages for games you don't have installed show their official name and icon, looked
  up on [nlib.cc](https://api.nlib.cc/) and cached on the SD card. Updates and DLC show their game's name. Turn it off
  in Settings > Receive > Look up game info online.
- If a package is older than what's installed, LocalSend NX asks before replacing it while the transfer waits.

### Changed

- Quick Save still accepts transfers on its own, but asks whether game packages are installed or saved. B saves them.

## 0.2.0 (2026-12-09)

### New

- **NSP installer.** When you receive an `.nsp`, LocalSend NX asks whether to install it to the SD card or system
  memory, then installs the game, update or DLC so it shows up on the HOME menu. Packages in History can be installed
  later too. Every file in the package is checked against its SHA-256 hash before anything is registered, a newer
  installed version isn't replaced without asking, content that's already installed is skipped, and a canceled or
  failed install removes what it copied. Packages that ask for a newer system version than the console has are
  installed anyway. Most packages need custom firmware with signature patches.
- The install prompt shows the game's icon, name and version, and whether the package holds the game, an update or
  DLC. For DLC, and packages whose details can't be read before installing, it uses the installed game's.

### Changed

- Faster receiving and installing. Data is now written to the SD card on a separate thread, so the network keeps
  receiving while the card is busy, with up to 64 MB of memory set aside for it depending on how much is free. When
  launched as an application (holding R on a game) the network receive buffer is also larger.

### Fixed

- Software update no longer fails with "The certificate validity starts in the future" on consoles whose clock is
  behind.

## 0.1.3 (2026-12-02)

### Fixed

- Software update no longer fails with "connection timed out" when the first GitHub download server it tries is slow
  or unreachable: every server address is tried in turn, with longer timeouts for downloads from the internet.

## 0.1.2 (2026-12-02)

### New

- **Software update in Settings.** Settings > About > Software update checks GitHub for the latest release, downloads
  it and offers to install it, then restarts. The download is checked against the release's SHA-256 checksum, and
  GitHub's certificate is verified against the Mozilla CA bundle, so nobody on your network can slip in a fake update.
- **Update notifications.** When a newer version is out, a small card appears for a few seconds at launch and the
  Settings tab gets a dot until you update. Turn this off with "Check for updates automatically".

## 0.1.1 (2026-12-01)

### New

- **Install and update any homebrew.** Send the Switch any `.nro` and LocalSend NX recognizes it from its built-in
  title and author. If you already have that app (anywhere in `/switch/`, one folder deep, or `hbmenu.nro`), it offers
  to update it in place, so Homebrew Menu entries and forwarders keep working. If you don't, it offers to install it
  to `/switch/<title>/<title>.nro`. The prompt shows the app's icon, the version being sent compared with the one
  installed, and where the file goes. Sending a newer LocalSend NX still updates and restarts it.
- **Receive via link button** under the device name on the Receive tab, like the official app. It replaces the
  "From a browser" pill.

### Changed

- **Quick Save moved to Settings** as two toggles, "Quick Save" and "Quick Save for 'Favorites'", matching the
  official app. The Receive tab no longer has the Quick Save control.
- **The Receive tab can be navigated with the D-pad.** Press Right from the tab list to reach Receive via link, Up for
  History, A to open, B to go back. The on-screen buttons no longer show controller letters; X (History) and
  − (Receive via link) still work as shortcuts.
- Larger History and Receive via link buttons.

## 0.1.0 (2026-12-01)

First release.

- Works with the official LocalSend apps on Windows, macOS, Linux, Android and iOS (protocol v2.1, HTTPS).
- Send and receive files, folders and text, with Quick Save and an optional PIN.
- Album browser with thumbnails grouped by day, and a file browser for the whole SD card.
- Favorites, add a device by IP, and send to several devices in one go.
- Share via link with a QR code, and receive from any browser.
- History of received files and messages.
- Files over 4 GB on FAT32 SD cards; transfers that don't fit are declined up front.
- Keeps transferring behind the HOME menu (application mode) and keeps the console awake.
- Updates itself when sent a newer `localsend-nx.nro`.
- English, Español, Français, Deutsch and 日本語.
