# Contributing to SQLNav

*[Leggi in italiano](docs/it/contribuire.md)*

You can write issues and pull requests in English or Italian.

## Reporting problems

- **Bugs and ideas:** open an [issue](https://github.com/LucaMaroglio/SQLNav/issues/new/choose).
- **Security problems:** report them privately, as explained in [SECURITY.md](SECURITY.md).

Remove passwords, server addresses and real data from logs, screenshots and SQL.

## Changing the code

Before a large change open an issue, to agree on the approach. The
[README](README.md#features) lists what is out of scope. Then:

1. create a branch from `main`;
2. add or update the tests (Qt Test) for what you change;
3. run `scripts/build.sh`, which builds with AddressSanitizer and
   UndefinedBehaviorSanitizer and runs the tests;
4. if the change concerns a database server, run `scripts/build.sh --db-tests` too;
5. open a pull request that explains the reason for the change and says on which
   system you tried it.

Requirements and options are in the [README](README.md#building-from-source). Use
only the **test containers** or SQLite files, never real servers.

## Conventions

- C++20 with Qt 6 Widgets and KDE Frameworks 6. The databases are reached through
  `libmariadb`, `libpq` and `sqlite3`: QtSql is not used.
- Differences between Linux and macOS stay in `src/platform/linux` and
  `src/platform/mac`. A change to the common code must work on both.
- Texts of the interface are in English, inside `i18n()`; the Italian translation is
  in `po/it/sqlnav.po`: see [docs/localization.md](docs/localization.md).
- Passwords stay in the system keychain, never in profiles or logs.
- Do not use icons, logos or graphics of other programs.
- Comments and commit messages in the project are in Italian; English is fine in
  contributions.
- Documents for users exist in English and Italian: update both, or say in the pull
  request that a translation is needed.

## License

Contributions are released under the [GNU GPL 3.0](LICENSE) (`GPL-3.0-only`), like
the rest of the project. Each source file starts with the SPDX header.
