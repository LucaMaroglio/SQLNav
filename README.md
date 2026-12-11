<p align="center">
    <img src="icons/logo.png#gh-light-mode-only" height="200" width="200" alt="SQLNav"/>
    <img src="icons/logoDark.png#gh-dark-mode-only" height="200" width="200" alt="SQLNav"/>
</p>

# SQLNav for Linux

*[Leggi in italiano](README.it.md)*

🌐 **Website:** [lucamaroglio.github.io/SQLNav](https://lucamaroglio.github.io/SQLNav/)

**SQLNav** is a graphical database client designed for **KDE Plasma 6**. It
connects to **MySQL**, **MariaDB**, **PostgreSQL** and **SQLite**, also
through an SSH tunnel, and brings object browsing, data editing, an SQL
editor, SQL dumps and administration tools together in a single window.

It is written in C++20 with Qt 6 and KDE Frameworks 6 and talks to the
servers through their native client libraries (`libmariadb`, `libpq`,
`sqlite3`), without QtSql.

The user interface is available in English and Italian, follows the system's light or dark color scheme, and is loosely inspired by a well-known database management tool (Navicat).

Initially, I considered naming this project NaviCraft, DBCraft, or SqlCraft, but my goal is to create a tool that draws inspiration from existing products while remaining distinct: not all the features of commercial products will be replicated, and new ones will be introduced. That's why I chose a different name: SQLNav!

Current version: **0.1.1** — see the [release notes](docs/en/releases/0.1.1.md)
(previous version: [0.1.0](docs/en/releases/0.1.0.md)).

<p align="center">
    <img src="docs/screenshot/en/main-window.png" width="800" alt="Main window"/>
</p>

## Features

**Connections**
- profiles for MySQL, MariaDB, PostgreSQL and SQLite, organized in groups and
  with a color per environment (development, test, production);
- TLS and SSH tunnels (password, key, agent) with host key verification
  against `~/.ssh/known_hosts`;
- passwords stored in the system keychain (KWallet or Secret Service), never
  in the profile file; import and export of profiles.

**Browsing and data**
- object browser with databases, schemas, tables, views, functions,
  procedures, triggers, indexes and sequences; an *Objects* tab with a
  detailed list or a read-only **ER diagram** and a toolbar (*Open, Design,
  New, Delete, Import, Export*) that acts on all the objects selected with
  Ctrl/Shift+click; information pane with the DDL;
- data grid with filters, multi-column sorting and paging; row editing in
  **a single transaction** with an SQL preview; value editor (text, JSON,
  hexadecimal, images); form view.

**SQL editor**
- syntax highlighting and completion (KTextEditor), multiple result sets per
  run, `EXPLAIN`, formatting, snippets and history;
- **visual query builder** (tables, joins, conditions, sorting).

**Structure and transfers**
- table designer (fields, indexes, foreign keys, checks, triggers, options)
  that shows the generated `ALTER` before applying it; view and routine
  designers;
- **SQL dump** of structure and/or data (also `.sql.gz`) and **execution of
  `.sql` files** with progress and log;
- import and export of delimited text, CSV, JSON, XML and XLSX; copy of
  tables between databases and servers by drag and drop;
- **structure synchronization** between two databases or schemas of the
  same engine, with a DDL comparison and a script you can edit before
  running it.

**Administration**
- server monitor: processes (with termination), variables, status;
- basic users and privileges (MySQL/MariaDB and PostgreSQL roles).

Out of scope: Oracle, SQL Server, MongoDB, events, automation, ER modeling,
backup/restore, cloud services, HTTP tunnels.

## Screenshots

| | |
|---|---|
| ![Data grid](docs/screenshot/en/data-grid.png) | ![SQL editor](docs/screenshot/en/sql-editor.png) |
| ![Table designer](docs/screenshot/en/table-designer.png) | ![ER diagram](docs/screenshot/en/er-diagram.png) |
| ![Structure synchronization](docs/screenshot/en/structure-sync.png) | ![Query builder](docs/screenshot/en/query-builder.png) |
| ![Dark color scheme](docs/screenshot/en/dark-theme.png) | ![Actions on several selected tables](docs/screenshot/en/multiple-selection.png) |

## Installation (Flatpak)

The `sqlnav-0.1.1.flatpak` package is attached to the
[**v0.1.1** release](https://github.com/LucaMaroglio/SQLNav/releases). It uses
the KDE 6 runtime from Flathub, so it works on both Plasma 6 and Plasma 5:

```bash
flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
flatpak install --user sqlnav-0.1.1.flatpak
flatpak run it.lucamaroglio.sqlnav
```

The first installation also downloads the `org.kde.Platform//6.11` runtime
(about 400 MB). Afterwards SQLNav appears in the application menu under
*Development*. Permissions, updates and removal are described in
[docs/en/packaging.md](docs/en/packaging.md).

## Building from source

Requirements: CMake ≥ 3.25, Ninja, a C++20 compiler, Qt ≥ 6.6, KDE
Frameworks ≥ 6.10 (CoreAddons, Config, I18n, XmlGui, IconThemes,
WidgetsAddons, TextEditor, SyntaxHighlighting, Archive, ColorScheme), Extra
CMake Modules, `libmariadb`, `libpq`, `sqlite3`, `libssh`, QtKeychain for
Qt 6, `zlib`.

```bash
scripts/build.sh --check --release   # checks the dependencies, builds and runs the tests
build/release/bin/sqlnav
```

Without options, `scripts/build.sh` produces a debug build with
AddressSanitizer and UndefinedBehaviorSanitizer. The Flatpak is built with
`scripts/flatpak.sh` (see [docs/en/packaging.md](docs/en/packaging.md)).

### Tests

The tests (Qt Test) cover both the core and the user interface. Those that
need a server run only against **test containers** (Podman: MariaDB,
MySQL 8, PostgreSQL and an SSH server), never against real servers:

```bash
dev/testdb.sh up                     # starts the test containers
scripts/build.sh --db-tests          # builds and runs all the tests
```

## Documentation

- [docs/en/packaging.md](docs/en/packaging.md) — Flatpak and metadata;
- [docs/en/localization.md](docs/en/localization.md) — translations;
- [docs/en/manual-tests.md](docs/en/manual-tests.md) — checks to perform by
  hand in the GUI;
- [docs/en/icons.md](docs/en/icons.md) — application icons;
- [docs/en/releases/](docs/en/releases/) — release notes.

Source code comments are in Italian.

## License

SQLNav is free software, released under the
[GNU GPL 3.0](LICENSE) (`GPL-3.0-only`). The AppStream metadata is CC0-1.0.

© 2026 Luca Maroglio
