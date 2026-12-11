<p align="center">
    <img src="icons/logo.png#gh-light-mode-only" height="200" width="200" alt="SQLNav"/>
    <img src="icons/logoDark.png#gh-dark-mode-only" height="200" width="200" alt="SQLNav"/>
</p>

# SQLNav per Linux

*[Read in English](README.md)*

🌐 **Sito:** [lucamaroglio.github.io/SQLNav](https://lucamaroglio.github.io/SQLNav/it/)

**SQLNav** è un client grafico per database pensato per **KDE Plasma 6**: si
collega a **MySQL**, **MariaDB**, **PostgreSQL** e **SQLite**, anche tramite un
tunnel SSH, e riunisce in un'unica finestra navigazione degli oggetti,
modifica dei dati, editor SQL, dump e strumenti di amministrazione.

È scritto in C++20 con Qt 6 e KDE Frameworks 6 e usa direttamente le
librerie client dei server (`libmariadb`, `libpq`, `sqlite3`), senza QtSql.

L'interfaccia è in italiano e in inglese, segue il tema chiaro o scuro del sistema ed è liberamente ispirata ad un famoso programma di gestione database (Navicat).

Inizialmente avevo pensato di chiamare questo progetto NaviCraft, DBCraft o SqlCraft, ma il mio obiettivo è realizzare uno strumento ispirato ma differente: non tutte le funzionalità dei prodotti commerciali saranno replicate e verranno aggiunte nuove feature. Per questo motivo il nome è differente: SQLNav!

Versione attuale: **0.1.1** — vedi le [note di rilascio](docs/rilasci/0.1.1.md)
(versione precedente: [0.1.0](docs/rilasci/0.1.0.md)).

<p align="center">
    <img src="docs/screenshot/tema-chiaro-avvio.png" width="800" alt="Finestra principale"/>
</p>

## Funzioni

**Connessioni**
- profili per MySQL, MariaDB, PostgreSQL e SQLite, raggruppabili e con un
  colore per ambiente (sviluppo, test, produzione);
- TLS, tunnel SSH (password, chiave, agente) con verifica della chiave
  dell'host su `~/.ssh/known_hosts`;
- password nel portachiavi di sistema (KWallet o Secret Service), mai nel
  file dei profili; import ed export dei profili.

**Navigazione e dati**
- navigatore con database, schemi, tabelle, viste, funzioni, procedure,
  trigger, indici e sequenze; scheda *Oggetti* con elenco dettagliato o
  **diagramma ER** in sola lettura e una toolbar (*Apri, Progetta, Nuovo,
  Elimina, Importa, Esporta*) che agisce su tutti gli oggetti selezionati con
  Ctrl/Maiusc+clic; pannello informazioni con il DDL;
- griglia dei dati con filtri, ordinamento su più colonne e paginazione;
  modifica di righe in **un'unica transazione** con anteprima SQL; editor dei
  valori (testo, JSON, esadecimale, immagini); vista Form.

**Editor SQL**
- evidenziazione e completamento (KTextEditor), più risultati per
  esecuzione, `EXPLAIN`, formattazione, snippet e cronologia;
- **generatore visuale di query** (tabelle, join, condizioni, ordinamento).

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
- utenti e privilegi di base (MySQL/MariaDB e ruoli PostgreSQL).

Non sono previsti: Oracle, SQL Server, MongoDB, eventi, automazioni,
modellazione ER, backup/restore, servizi cloud, tunnel HTTP.

## Schermate

| | |
|---|---|
| ![Griglia dei dati](docs/screenshot/fase3-griglia-modifiche.png) | ![Editor SQL](docs/screenshot/fase4-risultati.png) |
| ![Designer di tabelle](docs/screenshot/fase6-designer-campi.png) | ![Diagramma ER](docs/screenshot/fase9-er-diagramma.png) |
| ![Sincronizzazione della struttura](docs/screenshot/fase9-sync-confronto.png) | ![Generatore di query](docs/screenshot/fase9-query-builder.png) |
| ![Tema scuro](docs/screenshot/tema-scuro-query.png) | ![Dump SQL](docs/screenshot/fase5-dump.png) |

## Installazione (Flatpak)

Il pacchetto `sqlnav-0.1.1.flatpak` è allegato al
[rilascio **v0.1.1**](https://github.com/LucaMaroglio/SQLNav/releases). Usa il
runtime KDE 6 di Flathub, quindi funziona sia su Plasma 6 sia su Plasma 5:

```bash
flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
flatpak install --user sqlnav-0.1.1.flatpak
flatpak run it.lucamaroglio.sqlnav
```

La prima installazione scarica anche il runtime `org.kde.Platform//6.11`
(circa 400 MB). Dopo l'installazione SQLNav compare nel menu delle
applicazioni, in *Sviluppo*. Permessi, aggiornamento e disinstallazione sono
descritti in [docs/packaging.md](docs/packaging.md).

## Compilazione dai sorgenti

Requisiti: CMake ≥ 3.25, Ninja, un compilatore C++20, Qt ≥ 6.6, KDE
Frameworks ≥ 6.10 (CoreAddons, Config, I18n, XmlGui, IconThemes,
WidgetsAddons, TextEditor, SyntaxHighlighting, Archive, ColorScheme), Extra CMake Modules,
`libmariadb`, `libpq`, `sqlite3`, `libssh`, QtKeychain per Qt 6, `zlib`.

```bash
scripts/build.sh --check --release   # controlla le dipendenze, compila ed esegue i test
build/release/bin/sqlnav
```

`scripts/build.sh` senza opzioni produce una build di debug con
AddressSanitizer e UndefinedBehaviorSanitizer. Il Flatpak si costruisce con
`scripts/flatpak.sh` (vedi [docs/packaging.md](docs/packaging.md)).

### Test

I test (Qt Test) coprono il nucleo e l'interfaccia. Quelli che usano i
server girano solo su **container di prova** (Podman: MariaDB, MySQL 8,
PostgreSQL e un server SSH), mai su server reali:

```bash
dev/testdb.sh up                     # avvia i container di prova
scripts/build.sh --db-tests          # compila ed esegue tutti i test
```

## Documentazione

- [docs/packaging.md](docs/packaging.md) — Flatpak e metadati;
- [docs/localizzazione.md](docs/localizzazione.md) — traduzioni;
- [docs/test-manuali.md](docs/test-manuali.md) — verifiche da fare a mano;
- [docs/rilasci/](docs/rilasci/) — note di rilascio.

La documentazione in inglese è in [docs/en/](docs/en/).

## Licenza

SQLNav è software libero, distribuito con licenza
[GNU GPL 3.0](LICENSE) (`GPL-3.0-only`). I metadati AppStream sono CC0-1.0.

© 2026 Luca Maroglio
