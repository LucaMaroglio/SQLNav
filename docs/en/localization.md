# SQLNav — Localization

The strings in the source code are in **English** (KDE convention). The
Italian translation is in `po/it/sqlnav.po` and is loaded at run time by
KI18n (gettext).

## Where things are

| File | Contents |
|---|---|
| `src/**/*.cpp` | strings marked with `i18n()`, `i18nc()` (with context), `i18np()` (plurals), `kli18n()` (static tables) |
| `data/sqlnavui.rc` | menu and toolbar texts (`<text>`), with `translationDomain="sqlnav"` |
| `po/sqlnav.pot` | generated template: all the strings to translate (not edited by hand) |
| `po/it/sqlnav.po` | Italian translation (this is the file to edit) |
| `scripts/update-translations.sh` | extracts the strings and updates the `.po` files |
| `CMakeLists.txt` → `ki18n_install(po)` | compiles the `.po` files into `.mo` at every build |

## Workflow

1. After adding or changing texts in the sources:

   ```bash
   scripts/update-translations.sh
   ```

   It regenerates `po/sqlnav.pot` and merges it into `po/it/sqlnav.po` with
   `msgmerge`: existing translations are kept, those whose original changed
   become *fuzzy* (to be reviewed), new ones are empty. At the end it prints
   the statistics.

2. Translate `po/it/sqlnav.po`:
   - with **Lokalize** (`sudo apt install lokalize`), the KDE tool: it shows
     untranslated and fuzzy entries, the translation memory and the
     contexts;
   - or with a text editor: fill in `msgstr` and remove `fuzzy` from the
     `#,` line of the reviewed entries;
   - the `%1`, `%2` placeholders must stay; `&` marks the keyboard
     accelerator (e.g. `&Connessione`); `msgctxt` is the context and is not
     translated.

3. Check and test:

   ```bash
   scripts/update-translations.sh --stats
   ```

   ```bash
   scripts/build.sh --no-tests --run
   ```

   The build compiles the catalog into
   `build/<preset>/locale/it/LC_MESSAGES/sqlnav.mo`. The executable started
   from the build folder uses that catalog (`Ui::initLocalization()`), so no
   installation is needed.

## User interface language

It follows the system language (Plasma: System Settings ▸ Region & Language;
macOS: System Settings ▸ General ▸ Language & Region).
To try another language without changing the system:

```bash
LANGUAGE=en build/debug/bin/sqlnav
```

## Adding a language

```bash
mkdir -p po/de && msginit --no-translator -l de_DE.UTF-8 -i po/sqlnav.pot -o po/de/sqlnav.po
```

`ki18n_install(po)` compiles and installs it automatically.
