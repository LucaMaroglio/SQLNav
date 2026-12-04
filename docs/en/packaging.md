# Packaging

SQLNav is distributed as a **Flatpak** with the KDE 6 runtime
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
scripts/flatpak.sh --bundle    # also creates sqlnav-<version>.flatpak
flatpak run it.lucamaroglio.sqlnav
```

The `flatpak-build/`, `flatpak-repo/` and `.flatpak-builder/` folders and the
`*.flatpak` files are ignored by git. The build uses the sources in the
working directory (without `build/`, `.git` and `docs/`), not the last
commit.

## Installing on another system (e.g. Plasma 5)

Copy `sqlnav-<version>.flatpak` to the system and install it for the user;
the KDE 6 runtime is downloaded from Flathub (the package references it):

```bash
flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
flatpak install --user sqlnav-0.1.1.flatpak
flatpak run it.lucamaroglio.sqlnav
```

To update with a newer package:
`flatpak install --user --reinstall sqlnav-0.1.1.flatpak` (replaces the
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

## Differences from the native build

- Configuration and data live in `~/.var/app/it.lucamaroglio.sqlnav/` (not
  in `~/.config`): the connections of the native build do **not** show up in
  the Flatpak. They can be exported and imported with *File ▸
  Export/Import Connections*; passwords are not in the exported file and
  must be entered again by editing each connection.
- The command is `flatpak run it.lucamaroglio.sqlnav`; the application menu
  entry is the same.
- Outside the home folder (e.g. `/srv`, disks under `/media`) files can be
  opened only through the portal's file chooser; SQLite files outside the
  home folder must be copied into it, or a permission can be added with
  `flatpak override --user --filesystem=<path> it.lucamaroglio.sqlnav`.
