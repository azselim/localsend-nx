# Changelog

## 0.2.0 (unreleased)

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
