# Packaging

SQLNav si distribuisce come **Flatpak** per Linux e come **DMG** per
[macOS](#macos). I metadati e la versione sono comuni.

## Linux

Su Linux SQLNav si distribuisce come **Flatpak** con il runtime KDE 6
(`org.kde.Platform//6.11`): lo stesso pacchetto vale per Plasma 6 (obiettivo
principale) e per Plasma 5 (secondario), perché Qt 6 e KDE Frameworks 6 sono
nel runtime e non nel sistema.

| File | Contenuto |
|---|---|
| `packaging/flatpak/it.lucamaroglio.sqlnav.yml` | manifest: runtime, permessi, dipendenze compilate (MariaDB Connector/C, libpq, libssh, QtKeychain) e SQLNav |
| `data/it.lucamaroglio.sqlnav.desktop` | voce del menu delle applicazioni |
| `data/it.lucamaroglio.sqlnav.metainfo.xml` | metadati AppStream (Discover, `flatpak info`) |
| `scripts/flatpak.sh` | build, installazione per l'utente e pacchetto `.flatpak` |

Controlli dei metadati (sola lettura):

```bash
desktop-file-validate data/it.lucamaroglio.sqlnav.desktop
appstreamcli validate --no-net --pedantic data/it.lucamaroglio.sqlnav.metainfo.xml
```

## Build su Plasma 6

```bash
scripts/flatpak.sh --deps      # la prima volta: SDK e runtime da Flathub (--user, ~1,6 GB)
scripts/flatpak.sh             # compila e installa per l'utente
scripts/flatpak.sh --bundle    # crea anche SQLNav-<versione>.flatpak
flatpak run it.lucamaroglio.sqlnav
```

Le cartelle `flatpak-build/`, `flatpak-repo/`, `.flatpak-builder/` e i file
`*.flatpak` sono esclusi da git. La build usa i sorgenti della cartella di
lavoro (senza `build/`, `.git` e `docs/`), non l'ultimo commit.

## Installazione su un altro sistema (es. Plasma 5)

Si copia `SQLNav-<versione>.flatpak` sul sistema e si installa per l'utente;
il runtime KDE 6 si scarica da Flathub (il pacchetto ne contiene il
riferimento). Fino alla 0.2.1 il nome del file è in minuscolo
(`sqlnav-0.2.1.flatpak`):

```bash
flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
flatpak install --user SQLNav-<versione>.flatpak
flatpak run it.lucamaroglio.sqlnav
```

SQLNav si aggiorna [da sé](#aggiornamenti-dallapp). Per farlo a mano:
`flatpak install --user --reinstall SQLNav-<versione>.flatpak` (sostituisce la
versione installata; connessioni e impostazioni restano). Le traduzioni sono
dentro l'app (`separate-locales: false`): con l'estensione `.Locale`
separata, predefinita in flatpak-builder, il pacchetto `.flatpak` non le
conterrebbe e l'interfaccia resterebbe in inglese.

Disinstallazione: `flatpak uninstall --user it.lucamaroglio.sqlnav`. I dati
restano in `~/.var/app/it.lucamaroglio.sqlnav/`; si eliminano con
`--delete-data`, che è un'operazione **distruttiva** (connessioni salvate,
cronologia).

## Permessi (sandbox)

| Permesso | Motivo |
|---|---|
| `--share=network` | server di database e tunnel SSH |
| `--socket=wayland`, `--socket=fallback-x11`, `--device=dri` | finestra |
| `--socket=ssh-auth` | chiavi caricate nell'agente SSH |
| `--filesystem=home` | file SQLite (con `-journal`/`-wal` nella stessa cartella: il portale documenti espone un file solo), dump, import/export, chiavi e `known_hosts` in `~/.ssh` |
| `--talk-name=org.kde.kwalletd6`, `org.kde.kwalletd5`, `org.freedesktop.secrets` | password nel portachiavi (KWallet su Plasma 6 e 5, Secret Service) |
| `--talk-name=org.freedesktop.Notifications` | notifiche |
| `--talk-name=org.freedesktop.Flatpak` | aggiornamento dall'app (`flatpak install` sul sistema) e pannello Console (shell del sistema) |

⚠️ `org.freedesktop.Flatpak` permette di eseguire comandi fuori dalla sandbox.
Si può togliere: SQLNav propone allora la pagina di download invece di
aggiornarsi da sé, e la Console apre una shell dentro la sandbox.

```bash
flatpak override --user --no-talk-name=org.freedesktop.Flatpak it.lucamaroglio.sqlnav
```

## Differenze rispetto alla build nativa

- Configurazione e dati in `~/.var/app/it.lucamaroglio.sqlnav/` (non in
  `~/.config`): le connessioni della build nativa **non** compaiono nel
  Flatpak. Si possono esportare e importare da *File ▸ Esporta/Importa
  connessioni*; le password sono nel file solo se si sceglie *Includi le
  password salvate*, altrimenti si reinseriscono modificando ogni connessione.
- Il comando è `flatpak run it.lucamaroglio.sqlnav`; dal menu delle
  applicazioni la voce è la stessa.
- Fuori dalla cartella home (es. `/srv`, dischi in `/media`) i file si
  aprono solo tramite la finestra di scelta dei file del portale; i file
  SQLite fuori dalla home vanno copiati nella home oppure si aggiunge un
  permesso con `flatpak override --user --filesystem=<percorso> it.lucamaroglio.sqlnav`.

## Aggiornamenti dall'app

Pochi secondi dopo l'avvio SQLNav legge l'ultimo rilascio dall'API di GitHub, in
background. Se è più recente compare una finestra con *Scarica e aggiorna*; senza
rete, o se non ci sono novità, non compare nulla. Il controllo si ripete con
*Controlla aggiornamenti…* (menu *Aiuto*; su macOS menu *SQLNav*). Al termine si può
riavviare subito o più tardi.

| Sistema | Pacchetto | Installazione |
|---|---|---|
| Linux, Flatpak x86_64 | `SQLNav-<versione>.flatpak` | `flatpak install --reinstall` per l'utente o per il sistema, come la copia in uso |
| macOS | `SQLNav-<versione>-<architettura>.dmg` | la nuova app si copia accanto a quella in uso e la sostituisce alla chiusura |
| Windows (futuro) | `SQLNav-<versione>-<architettura>.exe` | programma di installazione avviato alla chiusura; requisiti in `src/platform/windows/updateinstaller.cpp` |
| Build dai sorgenti, cartella non scrivibile | — | si apre la pagina del rilascio |

Regole per i rilasci:

- il tag è `v<versione>` e il rilascio non è una bozza né una versione preliminare;
- i nomi dei file sono quelli della tabella: con un nome diverso SQLNav apre la
  pagina del rilascio invece di aggiornarsi;
- i file vanno caricati prima di pubblicare il rilascio.

Il file scaricato si installa solo se dimensione e SHA-256 sono quelli indicati da
GitHub. È un controllo di integrità: i pacchetti non hanno una firma propria, quindi
l'autenticità dipende dall'account GitHub e da HTTPS.

Il codice comune è in `src/core/update/` e `src/ui/update/`; la sola parte diversa per
ogni sistema è `src/platform/<sistema>/updateinstaller.cpp`. Per provare con un
server locale si cambia l'indirizzo con `-DSQLNAV_UPDATE_URL=…`.

## macOS

Due immagini disco separate, una per architettura, ognuna con un'app
autosufficiente (Qt, KDE Frameworks, librerie dei database, traduzioni):

| File | Sistema |
|---|---|
| `SQLNav-<versione>-arm64.dmg` | Apple Silicon, macOS 26 o successivo |
| `SQLNav-<versione>-x86_64.dmg` | Intel, macOS 13.3 o successivo; Apple Silicon con macOS 13.3–15, tramite Rosetta |

```bash
scripts/macos-package.sh            # Apple Silicon
scripts/macos-package.sh --intel    # Intel
```

Servono Xcode 26, le dipendenze di KDE Craft in `~/CraftRoot-<architettura>`, le
librerie di `packaging/macos/build-db-libs.sh` e la correzione di Qt di
`packaging/macos/build-qtbase.sh`. Senza quest'ultima, Qt 6.11.1 può far chiudere
l'app con macOS 27.2, 26.7.2, 15.8.2 e successivi (QTBUG-147602): lo script se ne
accorge e non crea il pacchetto. I risultati sono in `out/`
(esclusa da git) e sostituiscono quelli precedenti. Lo script si ferma se un
file del pacchetto dipende da qualcosa che sta fuori dall'app, se è per
un'altra architettura o se richiede un macOS più recente di quello dichiarato.

| File | Contenuto |
|---|---|
| `packaging/macos/Info.plist.in` | identificativo, versione, icona, tipi di file, permessi |
| `packaging/macos/build-icon.sh` | icona: `Assets.car` e `SQLNav.icns` da `icons/macos/SQLNav.icon` |
| `scripts/macos-package.sh` | build, bundle, controlli, firma e `.dmg` |
| `packaging/macos/libcxx-compat.cpp` | solo Intel: `std::pmr`, che manca nella libreria C++ di macOS 13 e serve a KTextEditor e KConfigWidgets |
| `packaging/macos/build-qtbase.sh` | corregge QtGui 6.11.1 con la patch ufficiale in `packaging/macos/qt-patches/`; non serve più da Qt 6.11.2 |
| `packaging/macos/qt-colorspace-check.c` | controllo della correzione, eseguito da `macos-package.sh` |
| `packaging/macos/build-test-kit.sh` | kit di prova (`.zip`) per un Mac senza ambiente di sviluppo: test automatici, schermate e prove a mano |

### Installazione e primo avvio

Si apre il `.dmg` e si trascina SQLNav in *Applicazioni*. L'app non ha un
certificato Apple (firma ad hoc), quindi al primo avvio macOS la blocca:

- **macOS 13 e 14**: clic destro sull'app ▸ *Apri* ▸ *Apri*.
- **macOS 15 e successivi**: si prova ad aprirla, poi *Impostazioni di Sistema ▸
  Privacy e sicurezza ▸ Apri comunque*.

Dopo un aggiornamento il Portachiavi può chiedere di nuovo l'accesso alle
password salvate: si risponde *Consenti sempre*. Da macOS 15 il primo
collegamento a un server della rete locale chiede un permesso.

In alternativa ai passaggi qui sopra, si toglie la quarantena dal Terminale.
⚠️ Il comando salta il controllo di macOS: va usato solo con un pacchetto
scaricato dalla pagina dei rilasci.

```bash
xattr -dr com.apple.quarantine /Applications/SQLNav.app
```

### Aggiornamento e disinstallazione

SQLNav si aggiorna [da sé](#aggiornamenti-dallapp). Per farlo a mano si
trascina la nuova versione in *Applicazioni*, sostituendo quella presente: connessioni e impostazioni restano. Per disinstallare si sposta
l'app nel Cestino. I dati restano in `~/Library/Preferences/sqlnav/`
(connessioni, senza password) e `~/Library/Preferences/sqlnavrc` (impostazioni);
le password nel Portachiavi si eliminano eliminando prima le connessioni da
SQLNav.
