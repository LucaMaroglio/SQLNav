# Packaging (fase 8)

SQLNav si distribuisce come **Flatpak** con il runtime KDE 6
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

## Build sulla VM Plasma 6

```bash
scripts/flatpak.sh --deps      # la prima volta: SDK e runtime da Flathub (--user, ~1,6 GB)
scripts/flatpak.sh             # compila e installa per l'utente
scripts/flatpak.sh --bundle    # crea anche sqlnav-<versione>.flatpak
flatpak run it.lucamaroglio.sqlnav
```

Le cartelle `flatpak-build/`, `flatpak-repo/`, `.flatpak-builder/` e i file
`*.flatpak` sono esclusi da git. La build usa i sorgenti della cartella di
lavoro (senza `build/`, `.git` e `docs/`), non l'ultimo commit.

## Installazione sulla VM Plasma 5

Si copia `sqlnav-<versione>.flatpak` sulla VM e si installa per l'utente;
il runtime KDE 6 si scarica da Flathub (il pacchetto ne contiene il
riferimento):

```bash
flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
flatpak install --user sqlnav-0.1.1.flatpak
flatpak run it.lucamaroglio.sqlnav
```

Per aggiornare con un pacchetto nuovo:
`flatpak install --user --reinstall sqlnav-0.1.1.flatpak` (sostituisce la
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

## Differenze rispetto alla build nativa

- Configurazione e dati in `~/.var/app/it.lucamaroglio.sqlnav/` (non in
  `~/.config`): le connessioni della build nativa **non** compaiono nel
  Flatpak. Si possono esportare e importare da *File ▸ Esporta/Importa
  connessioni*; le password non sono nel file esportato e si reinseriscono
  modificando ogni connessione.
- Il comando è `flatpak run it.lucamaroglio.sqlnav`; dal menu delle
  applicazioni la voce è la stessa.
- Fuori dalla cartella home (es. `/srv`, dischi in `/media`) i file si
  aprono solo tramite la finestra di scelta dei file del portale; i file
  SQLite fuori dalla home vanno copiati nella home oppure si aggiunge un
  permesso con `flatpak override --user --filesystem=<percorso> it.lucamaroglio.sqlnav`.
