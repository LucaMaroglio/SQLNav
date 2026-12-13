# SQLNav — prove su un altro Mac

Kit per verificare il pacchetto su un Mac senza ambiente di sviluppo. Usa solo
il database SQLite di esempio: **nessun server reale va collegato**.

## 1. Prove automatiche (circa 10 minuti)

Nel Terminale, dalla cartella del kit:

```bash
bash prova.sh
```

Non installa nulla: scrive solo in `risultati-…` e in una cartella temporanea.
Durante le schermate si aprono e chiudono finestre: non usare il Mac.
Se il kit è in quarantena, lo script si ferma e mostra il comando da usare.

Alla fine resta un file `risultati-….zip`, da riportare sul Mac di sviluppo.

## 2. Prove a mano con il DMG

Si usa il file `SQLNav-….dmg`, così com'è arrivato. Per provare davvero il
blocco di Gatekeeper il kit deve arrivare con AirDrop o dal browser: una
chiavetta USB o `scp` in genere non mettono la quarantena.

| # | Prova | Risultato atteso |
|---|---|---|
| 1 | Aprire il DMG e trascinare SQLNav in *Applicazioni* | Copia senza errori |
| 2 | Doppio clic sull'app | macOS la blocca: sviluppatore non verificato |
| 3 | Clic destro ▸ *Apri* ▸ *Apri* (macOS 13 e 14) | L'app si avvia; dalla volta dopo basta il doppio clic |
| 4 | Icona in Finder, Dock e Launchpad | Nitida, senza riquadro grigio |
| 5 | Menu, finestre e pulsanti | In italiano, se il Mac è in italiano |
| 6 | *File ▸ Nuova connessione ▸ SQLite*, file `dev/data/sqlnav_test.sqlite` del kit | Tabelle visibili, griglia leggibile |
| 7 | Nuova query: `SELECT * FROM prodotti;` ed Esegui | Risultati; editor con colori e completamento |
| 8 | ⌘C, ⌘V, ⌘Z, ⌘A nell'editor; ⌘W chiude la scheda; ⌘, apre le impostazioni | Come indicato |
| 9 | Nuova connessione MariaDB: host `127.0.0.1`, utente e password inventati, *Salva la password*. Poi chiudere, riaprire l'app e modificare la connessione | Voce di SQLNav in *Accesso Portachiavi*; nessun errore |
| 10 | Tema chiaro e scuro dalle Impostazioni di Sistema | L'app cambia aspetto, testi e icone leggibili |
| 11 | Clic destro sull'icona nel Dock | Voci di SQLNav nel menu |
| 12 | Doppio clic su un file `.sql` ▸ *Apri con* ▸ SQLNav | Il file si apre in una scheda |

La prova 9 non si collega a nulla: se si preme *Prova connessione*, l'errore è atteso.

## 3. Pulizia

Eliminare in SQLNav le connessioni create (rimuove anche la password dal
Portachiavi), poi spostare nel Cestino l'app e la cartella del kit.
