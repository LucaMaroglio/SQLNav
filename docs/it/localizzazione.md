# SQLNav — Localizzazione

I testi nei sorgenti sono in **inglese** (convenzione KDE). La traduzione
italiana sta in `po/it/sqlnav.po` e si carica a runtime con KI18n (gettext).

## Dove stanno le cose

| File | Contenuto |
|---|---|
| `src/**/*.cpp` | stringhe marcate con `i18n()`, `i18nc()` (con contesto), `i18np()` (plurali), `kli18n()` (tabelle statiche) |
| `data/sqlnavui.rc` | testi di menu e toolbar (`<text>`), con `translationDomain="sqlnav"` |
| `po/sqlnav.pot` | modello generato: tutte le stringhe da tradurre (non si modifica a mano) |
| `po/it/sqlnav.po` | traduzione italiana (questo è il file da modificare) |
| `scripts/update-translations.sh` | estrae le stringhe e aggiorna i `.po` |
| `CMakeLists.txt` → `ki18n_install(po)` | compila i `.po` in `.mo` a ogni build |

## Flusso di lavoro

1. Dopo aver aggiunto o cambiato testi nei sorgenti:

   ```bash
   scripts/update-translations.sh
   ```

   Rigenera `po/sqlnav.pot` e lo unisce in `po/it/sqlnav.po` con `msgmerge`:
   le traduzioni esistenti restano, quelle il cui originale è cambiato diventano
   *fuzzy* (da ricontrollare), le nuove sono vuote. Alla fine stampa lo stato.

2. Tradurre `po/it/sqlnav.po`:
   - con **Lokalize** (`sudo apt install lokalize`), lo strumento KDE: mostra
     le voci non tradotte e fuzzy, la memoria di traduzione e i contesti;
   - oppure con un editor di testo: compilare `msgstr`, togliere `fuzzy` dalla
     riga `#,` delle voci ricontrollate;
   - i segnaposto `%1`, `%2` devono restare; `&` indica l'acceleratore da
     tastiera (es. `&Connessione`); `msgctxt` è il contesto, non si traduce.

3. Controllo e verifica:

   ```bash
   scripts/update-translations.sh --stats
   ```

   ```bash
   scripts/build.sh --no-tests --run
   ```

   La build compila il catalogo in `build/<preset>/locale/it/LC_MESSAGES/sqlnav.mo`.
   L'eseguibile avviato dalla cartella di build usa quel catalogo
   (`Ui::initLocalization()`), quindi non serve installare.

## Lingua dell'interfaccia

Segue la lingua del sistema (Plasma: Impostazioni di sistema ▸ Regione e
lingua; macOS: Impostazioni di Sistema ▸ Generali ▸ Lingua e zona).
Per provare un'altra lingua senza cambiare il sistema:

```bash
LANGUAGE=en build/debug/bin/sqlnav
```

## Aggiungere una lingua

```bash
mkdir -p po/de && msginit --no-translator -l de_DE.UTF-8 -i po/sqlnav.pot -o po/de/sqlnav.po
```

`ki18n_install(po)` la compila e la installa automaticamente.
