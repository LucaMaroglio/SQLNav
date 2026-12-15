# Packaging

SQLNav is distributed as a **Flatpak** for Linux and as a **DMG** for
[macOS](#macos). Metadata and version are shared.

## Linux

On Linux SQLNav is distributed as a **Flatpak** with the KDE 6 runtime
(`org.kde.Platform//6.11`): the same package works on Plasma 6 (main target)
and on Plasma 5 (secondary target), because Qt 6 and KDE Frameworks 6 come
with the runtime, not with the system.

| File | Contents |
|---|---|
| `packaging/flatpak/it.lucamaroglio.sqlnav.yml` | manifest: runtime, permissions, compiled dependencies (MariaDB Connector/C, libpq, libssh, QtKeychain) and SQLNav |
| `data/it.lucamaroglio.sqlnav.desktop` | application menu entry |
| `data/it.lucamaroglio.sqlnav.metainfo.xml` | AppStream metadata (Discover, `flatpak info`) |
| `scripts/flatpak.sh` | build, per-user installation and `.flatpak` bundle |

Metadata checks (read-only):

```bash
desktop-file-validate data/it.lucamaroglio.sqlnav.desktop
appstreamcli validate --no-net --pedantic data/it.lucamaroglio.sqlnav.metainfo.xml
```

## Building on Plasma 6

```bash
scripts/flatpak.sh --deps      # first time only: SDK and runtime from Flathub (--user, ~1.6 GB)
scripts/flatpak.sh             # builds and installs for the current user
scripts/flatpak.sh --bundle    # also creates SQLNav-<version>.flatpak
flatpak run it.lucamaroglio.sqlnav
```

The `flatpak-build/`, `flatpak-repo/` and `.flatpak-builder/` folders and the
`*.flatpak` files are ignored by git. The build uses the sources in the
working directory (without `build/`, `.git` and `docs/`), not the last
commit.

## Installing on another system (e.g. Plasma 5)

Copy `SQLNav-<version>.flatpak` to the system and install it for the user;
the KDE 6 runtime is downloaded from Flathub (the package references it). Up to
0.2.1 the file name is in lower case (`sqlnav-0.2.1.flatpak`):

```bash
flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
flatpak install --user SQLNav-<version>.flatpak
flatpak run it.lucamaroglio.sqlnav
```

SQLNav [updates itself](#updating-from-the-application). To do it by hand:
`flatpak install --user --reinstall SQLNav-<version>.flatpak` (replaces the
installed version; connections and settings are kept). Translations are
inside the application (`separate-locales: false`): with the separate
`.Locale` extension, the flatpak-builder default, the `.flatpak` bundle would
not contain them and the user interface would stay in English.

Removal: `flatpak uninstall --user it.lucamaroglio.sqlnav`. The data stays in
`~/.var/app/it.lucamaroglio.sqlnav/`; it is removed with `--delete-data`,
which is a **destructive** operation (saved connections, history).

## Permissions (sandbox)

| Permission | Reason |
|---|---|
| `--share=network` | database servers and SSH tunnels |
| `--socket=wayland`, `--socket=fallback-x11`, `--device=dri` | window |
| `--socket=ssh-auth` | keys loaded in the SSH agent |
| `--filesystem=home` | SQLite files (with `-journal`/`-wal` in the same folder: the document portal exposes a single file), dumps, import/export, keys and `known_hosts` in `~/.ssh` |
| `--talk-name=org.kde.kwalletd6`, `org.kde.kwalletd5`, `org.freedesktop.secrets` | passwords in the keychain (KWallet on Plasma 6 and 5, Secret Service) |
| `--talk-name=org.freedesktop.Notifications` | notifications |
| `--talk-name=org.freedesktop.Flatpak` | updating from the application (`flatpak install` on the system) and Console pane (system shell) |

⚠️ `org.freedesktop.Flatpak` allows commands to run outside the sandbox. It can be
removed: SQLNav then offers the download page instead of updating itself, and the
Console opens a shell inside the sandbox.

```bash
flatpak override --user --no-talk-name=org.freedesktop.Flatpak it.lucamaroglio.sqlnav
```

## Differences from the native build

- Configuration and data live in `~/.var/app/it.lucamaroglio.sqlnav/` (not
  in `~/.config`): the connections of the native build do **not** show up in
  the Flatpak. They can be exported and imported with *File ▸
  Export/Import Connections*; passwords are in the file only if *Include the
  saved passwords* is chosen, otherwise they must be entered again by editing
  each connection.
- The command is `flatpak run it.lucamaroglio.sqlnav`; the application menu
  entry is the same.
- Outside the home folder (e.g. `/srv`, disks under `/media`) files can be
  opened only through the portal's file chooser; SQLite files outside the
  home folder must be copied into it, or a permission can be added with
  `flatpak override --user --filesystem=<path> it.lucamaroglio.sqlnav`.

## Updating from the application

A few seconds after it starts, SQLNav reads the latest release from the GitHub API
in the background. If it is newer, a window with *Download and Update* appears;
without a network, or if there is nothing new, nothing is shown. *Check for Updates…*
(*Help* menu; *SQLNav* menu on macOS) repeats the check. When the update is
finished you can restart right away or later.

| System | Package | Installation |
|---|---|---|
| Linux, x86_64 Flatpak | `SQLNav-<version>.flatpak` | `flatpak install --reinstall` for the user or the system, like the copy in use |
| macOS | `SQLNav-<version>-<architecture>.dmg` | the new application is copied next to the one in use and replaces it on exit |
| Windows (future) | `SQLNav-<version>-<architecture>.exe` | setup program started on exit; requirements in `src/platform/windows/updateinstaller.cpp` |
| Build from source, folder not writable | — | the release page opens |

Rules for releases:

- the tag is `v<version>` and the release is neither a draft nor a pre-release;
- the file names are those in the table: with a different name SQLNav opens the
  release page instead of updating itself;
- the files must be uploaded before the release is published.

The downloaded file is installed only if its size and SHA-256 are those reported by
GitHub. This is an integrity check: the packages have no signature of their own, so
authenticity depends on the GitHub account and on HTTPS.

The shared code is in `src/core/update/` and `src/ui/update/`; the only part that
differs between systems is `src/platform/<system>/updateinstaller.cpp`. To test with a
local server, change the address with `-DSQLNAV_UPDATE_URL=…`.

## macOS

Two separate disk images, one for each architecture, each with a
self-contained application (Qt, KDE Frameworks, database libraries,
translations):

| File | System |
|---|---|
| `SQLNav-<version>-arm64.dmg` | Apple Silicon, macOS 26 or later |
| `SQLNav-<version>-x86_64.dmg` | Intel, macOS 13.3 or later; Apple Silicon with macOS 13.3–15, through Rosetta |

```bash
scripts/macos-package.sh            # Apple Silicon
scripts/macos-package.sh --intel    # Intel
```

Requirements: Xcode 26, the KDE Craft dependencies in
`~/CraftRoot-<architecture>`, the libraries built by
`packaging/macos/build-db-libs.sh` and the Qt fix applied by
`packaging/macos/build-qtbase.sh`. Without the latter, Qt 6.11.1 can crash the
application on macOS 27.2, 26.7.2, 15.8.2 and later (QTBUG-147602): the script
detects it and does not create the package. The results are in `out/` (ignored by git)
and replace the previous ones. The script stops if a file in the package
depends on anything outside the application, is built for another architecture
or requires a newer macOS than the declared one.

| File | Contents |
|---|---|
| `packaging/macos/Info.plist.in` | identifier, version, icon, file types, permissions |
| `packaging/macos/build-icon.sh` | icon: `Assets.car` and `SQLNav.icns` from `icons/macos/SQLNav.icon` |
| `scripts/macos-package.sh` | build, bundle, checks, signature and `.dmg` |
| `packaging/macos/libcxx-compat.cpp` | Intel only: `std::pmr`, missing from the macOS 13 C++ library and needed by KTextEditor and KConfigWidgets |
| `packaging/macos/build-qtbase.sh` | fixes QtGui 6.11.1 with the official patch in `packaging/macos/qt-patches/`; no longer needed from Qt 6.11.2 |
| `packaging/macos/qt-colorspace-check.c` | check for the fix, run by `macos-package.sh` |
| `packaging/macos/build-test-kit.sh` | test kit (`.zip`) for a Mac without a development environment: automatic tests, screenshots and manual checks |

### Installation and first launch

Open the `.dmg` and drag SQLNav to *Applications*. The application has no Apple
certificate (ad hoc signature), so macOS blocks it on first launch:

- **macOS 13 and 14**: right-click the application ▸ *Open* ▸ *Open*.
- **macOS 15 and later**: try to open it, then *System Settings ▸ Privacy &
  Security ▸ Open Anyway*.

After an update the Keychain may ask again for access to the saved passwords:
answer *Always Allow*. On macOS 15 and later the first connection to a server on
the local network asks for permission.

As an alternative to the steps above, remove the quarantine from the Terminal.
⚠️ The command skips the macOS check: use it only with a package downloaded from
the releases page.

```bash
xattr -dr com.apple.quarantine /Applications/SQLNav.app
```

### Update and removal

SQLNav [updates itself](#updating-from-the-application). To do it by hand, drag
the new version to *Applications*, replacing the existing one: connections and settings are kept. To uninstall, move the app to the Trash. The
data stays in `~/Library/Preferences/sqlnav/` (connections, without passwords)
and `~/Library/Preferences/sqlnavrc` (settings); to remove the passwords from
the Keychain, first delete the connections in SQLNav.
