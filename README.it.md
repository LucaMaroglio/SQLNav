<p align="center">
    <img src="icons/logo.png#gh-light-mode-only" height="200" width="200" alt="SQLNav"/>
    <img src="icons/logoDark.png#gh-dark-mode-only" height="200" width="200" alt="SQLNav"/>
</p>

<div align="center">

[![Release](https://img.shields.io/github/v/release/LucaMaroglio/SQLNav?style=flat&color=orange)](https://github.com/LucaMaroglio/SQLNav/releases)
[![Last Commit](https://img.shields.io/github/last-commit/LucaMaroglio/SQLNav?style=flat&color=green)](https://github.com/LucaMaroglio/SQLNav/commits/main)
[![Downloads](https://img.shields.io/github/downloads/LucaMaroglio/SQLNav/total?style=flat&color=yellow)](https://github.com/LucaMaroglio/SQLNav/releases)
[![License](https://img.shields.io/github/license/LucaMaroglio/SQLNav?style=flat&color=red)](LICENSE)
</div>

# SQLNav

*[Read in English](README.md)*

🌐 **Sito:** [sqlnav.com](https://sqlnav.com/it/)

**SQLNav** è un client grafico per database, libero e nativo, per **Linux** e
**macOS**. Si collega a **MySQL**, **MariaDB**, **PostgreSQL** e **SQLite**,
anche tramite un tunnel SSH, e riunisce in un'unica finestra navigazione degli
oggetti, modifica dei dati, editor SQL, dump SQL e strumenti di
amministrazione.

Inizialmente avevo pensato di chiamare questo progetto NaviCraft, DBCraft o SqlCraft, ma il mio obiettivo è realizzare uno strumento ispirato ma differente: non tutte le funzionalità dei prodotti commerciali saranno replicate e verranno aggiunte nuove feature. Per questo motivo il nome è differente: SQLNav!

È scritto in C++20 con Qt 6 e KDE Frameworks 6 e dialoga con i server tramite
le loro librerie client native (`libmariadb`, `libpq`, `sqlite3`), senza QtSql.
Le due versioni nascono dallo stesso codice sorgente.

L'interfaccia è disponibile in italiano e in inglese, segue l'aspetto chiaro o
scuro del sistema ed è liberamente ispirata a un famoso programma di gestione
database (Navicat).

Versione attuale: **0.2.3** — vedi le [note di rilascio](docs/it/rilasci/0.2.3.md)
(versioni precedenti: [0.2.2](docs/it/rilasci/0.2.2.md), [0.2.1](docs/it/rilasci/0.2.1.md),
[0.2.0](docs/it/rilasci/0.2.0.md), [0.1.1](docs/it/rilasci/0.1.1.md),
[0.1.0](docs/it/rilasci/0.1.0.md)).

<p align="center">
    <img src="docs/screenshot/tema-chiaro-avvio.png" width="800" alt="Finestra principale"/>
</p>

## Sistemi supportati

| Sistema | Requisiti | Pacchetto |
|---|---|---|
| Linux | KDE Plasma 6 (obiettivo principale) o Plasma 5; altri desktop con Flatpak | `SQLNav-0.2.3.flatpak` |
| macOS, Apple Silicon | macOS 26 o successivo | `SQLNav-0.2.3-arm64.dmg` |
| macOS, Intel | macOS 13.3 o successivo | `SQLNav-0.2.3-x86_64.dmg` |
| macOS, Apple Silicon con macOS 13.3–15 | Rosetta | `SQLNav-0.2.3-x86_64.dmg` |

Le funzioni sono le stesse su tutti i sistemi. Cambia solo l'integrazione con
il sistema:

| | Linux | macOS |
|---|---|---|
| Password | KWallet o Secret Service | Portachiavi |
| Menu | nella finestra | nella barra dei menu; *Impostazioni* ed *Esci* nel menu *SQLNav* |
| Tasto dei comandi | Ctrl | ⌘ |
| Eliminare un oggetto | Canc | ⌘⌫ |
| Aggiungere / eliminare un record | Ctrl+Ins / Ctrl+Canc | ⌘I / ⌘⌫ |
| Apertura dal gestore di file | no | file `.sql` e SQLite dal Finder |

## Funzioni

**Connessioni**
- profili per MySQL, MariaDB, PostgreSQL e SQLite, raggruppabili e con un
  colore per ambiente (sviluppo, test, produzione);
- TLS, tunnel SSH (password, chiave, agente) con verifica della chiave
  dell'host su `~/.ssh/known_hosts`;
- password nel portachiavi di sistema (KWallet o Secret Service su Linux,
  Portachiavi su macOS), mai nel file dei profili;
- import ed export delle connessioni nel formato di SQLNav (JSON) e in quello di
  Navicat (`.ncx`), con o senza password.

**Navigazione e dati**
- navigatore con database, schemi, tabelle, viste, funzioni, procedure,
  trigger, indici e sequenze; scheda *Oggetti* con elenco dettagliato o
  **diagramma ER** in sola lettura e una toolbar (*Apri, Progetta, Nuovo,
  Elimina, Importa, Esporta*) che agisce su tutti gli oggetti selezionati con
  Ctrl/Maiusc+clic (⌘/Maiusc+clic su macOS); pannello informazioni con il DDL;
- griglia dei dati con filtri, ordinamento su più colonne e paginazione;
  modifica di righe in **un'unica transazione** con anteprima SQL; editor dei
  valori (testo, JSON, esadecimale, immagini); vista Form.

**Editor SQL**
- evidenziazione e completamento (KTextEditor), più risultati per
  esecuzione, `EXPLAIN`, formattazione, snippet e cronologia;
- **generatore visuale di query** (tabelle, join, condizioni, ordinamento).

**Console**
- terminale con la shell del sistema in un pannello sotto le schede
  (*Strumenti ▸ Console*).

**Aggiornamenti**
- SQLNav avvisa quando esce una nuova versione, la scarica e la installa
  (*Controlla aggiornamenti…* nel menu *Aiuto*; su macOS nel menu *SQLNav*).

**Struttura e trasferimenti**
- designer di tabelle (campi, indici, chiavi esterne, check, trigger,
  opzioni) con l'`ALTER` generato e mostrato prima di applicarlo; designer di
  viste e routine;
- **dump SQL** di struttura e/o dati (anche `.sql.gz`) ed **esecuzione di
  file `.sql`** con avanzamento e registro;
- import ed export di testo delimitato, CSV, JSON, XML e XLSX; copia di
  tabelle fra database e server trascinandole nel navigatore;
- **sincronizzazione della struttura** fra due database o schemi dello
  stesso tipo, con confronto del DDL e script modificabile prima
  dell'esecuzione.

**Amministrazione**
- monitor del server: processi (con terminazione), variabili, stato;
- database: creazione, modifica ed eliminazione sul server (MySQL/MariaDB e
  PostgreSQL);
- utenti e privilegi di base (MySQL/MariaDB e ruoli PostgreSQL).

Non sono previsti: Oracle, SQL Server, MongoDB, eventi, automazioni,
modellazione ER, backup/restore, servizi cloud, tunnel HTTP.

## Schermate

| | |
|---|---|
| ![Griglia dei dati](docs/screenshot/fase3-griglia-modifiche.png) | ![Editor SQL](docs/screenshot/fase4-risultati.png) |
| ![Designer di tabelle](docs/screenshot/fase6-designer-campi.png) | ![Diagramma ER](docs/screenshot/fase9-er-diagramma.png) |
| ![Sincronizzazione della struttura](docs/screenshot/fase9-sync-confronto.png) | ![Generatore di query](docs/screenshot/fase9-query-builder.png) |
| ![Tema scuro](docs/screenshot/tema-scuro-query.png) | ![Azioni su più tabelle selezionate](docs/screenshot/fase7-oggetti-menu.png) |

## Installazione

Tutti i pacchetti sono allegati al [rilascio **v0.2.3**](https://github.com/LucaMaroglio/SQLNav/releases/tag/v0.2.3).

### Linux (Flatpak)

Il pacchetto usa il runtime KDE 6 di Flathub, quindi funziona sia su Plasma 6
sia su Plasma 5:

```bash
flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
flatpak install --user SQLNav-0.2.3.flatpak
flatpak run it.lucamaroglio.sqlnav
```

La prima installazione scarica anche il runtime `org.kde.Platform//6.11`
(circa 400 MB). Dopo l'installazione SQLNav compare nel menu delle
applicazioni, in *Sviluppo*.

### macOS (DMG)

Si scarica l'immagine adatta al proprio Mac (vedi la tabella sopra), la si apre
e si trascina SQLNav in *Applicazioni*. L'app non è firmata con un certificato
Apple, quindi la prima volta macOS la blocca:

- **macOS 13 e 14**: clic destro sull'app ▸ *Apri* ▸ *Apri*;
- **macOS 15 e successivi**: si prova ad aprirla, poi *Impostazioni di Sistema ▸
  Privacy e sicurezza ▸ Apri comunque*.

Dopo un aggiornamento il Portachiavi può chiedere di nuovo l'accesso alle
password salvate: si sceglie *Consenti sempre*.

Permessi, aggiornamento e disinstallazione sono descritti in
[docs/it/packaging.md](docs/it/packaging.md).

## Compilazione dai sorgenti

Requisiti: CMake ≥ 3.25, Ninja, un compilatore C++20, Qt ≥ 6.6, KDE
Frameworks ≥ 6.10 (CoreAddons, Config, I18n, XmlGui, IconThemes,
WidgetsAddons, TextEditor, SyntaxHighlighting, Archive, ColorScheme), Extra
CMake Modules, `libmariadb`, `libpq`, `sqlite3`, `libssh`, OpenSSL, QtKeychain per
Qt 6, `zlib`. Su macOS serve anche Xcode 26; Qt e KDE Frameworks arrivano da
KDE Craft.

```bash
scripts/build.sh --check --release   # controlla le dipendenze, compila ed esegue i test
scripts/build.sh --release --run     # compila, esegue i test e avvia SQLNav
```

Senza opzioni, `scripts/build.sh` produce una build di debug con
AddressSanitizer e UndefinedBehaviorSanitizer; su macOS `--intel` compila per
Intel. I pacchetti si costruiscono con `scripts/flatpak.sh` (Linux) e
`scripts/macos-package.sh` (macOS): vedi
[docs/it/packaging.md](docs/it/packaging.md).

### Test

I test (Qt Test) coprono il nucleo e l'interfaccia. Quelli che usano i
server girano solo su **container di prova** (Podman: MariaDB, MySQL 8,
PostgreSQL e un server SSH), mai su server reali:

```bash
dev/testdb.sh up                     # avvia i container di prova
scripts/build.sh --db-tests          # compila ed esegue tutti i test
```

## Documentazione

- [docs/it/packaging.md](docs/it/packaging.md) — Flatpak, DMG e metadati;
- [docs/it/localizzazione.md](docs/it/localizzazione.md) — traduzioni;
- [docs/it/test-manuali.md](docs/it/test-manuali.md) — verifiche da fare a mano;
- [docs/it/icone.md](docs/it/icone.md) — icone dell'applicazione;
- [docs/it/rilasci/](docs/it/rilasci/) — note di rilascio.

I commenti nel codice sorgente sono in italiano.

## Licenza

SQLNav è software libero, distribuito con licenza
[GNU GPL 3.0](LICENSE) (`GPL-3.0-only`). I metadati AppStream sono CC0-1.0.
La Console usa [libvterm](third_party/libvterm), incluso nei sorgenti con licenza MIT.

© 2026 Luca Maroglio
