# SQLNav — Test manuali nella GUI

Verifiche che i test automatici non coprono, da fare a mano sulla VM Plasma 6.
Tutte usano i **DB di prova** di `dev/testdb.sh`.

## 1. Password nel portachiavi (KWallet) e chiave SSH sconosciuta

**Cosa modifica sul sistema** (tutto reversibile, vedi "Pulizia"):

- `~/.config/sqlnav/connections.json`: profili delle connessioni (senza password);
- KWallet, cartella *SQLNav*: voci `<uuid>/password` e `<uuid>/ssh`;
- `~/.ssh/known_hosts`: una riga per `[127.0.0.1]:12222` (server SSH di prova).

Avvio:

```bash
dev/testdb.sh up
```

```bash
scripts/build.sh --no-tests --run
```

Se si avvia l'eseguibile di debug senza lo script, su KDE neon va tolta la
variabile `LD_PRELOAD` impostata dalla sessione (`neon_qtwebengine_shim.so`),
altrimenti ASan si ferma con "ASan runtime does not come first":

```bash
env -u LD_PRELOAD build/debug/bin/sqlnav
```

Passi:

1. *File ▸ Nuova connessione ▸ MariaDB…*
   - Generale: host `sqlnav-mariadb`, porta `3306`, utente `sqlnav`,
     password `sqlnav_test_pw`, ☑ Salva la password.
   - Tunnel SSH: ☑ Connetti tramite tunnel SSH, host `127.0.0.1`, porta `12222`,
     utente `sqlnav`, autenticazione Password, password `sqlnav_ssh_pw`, ☑ Salva.
2. *Prova connessione*: deve comparire la finestra **"Chiave host SSH
   sconosciuta"** con l'impronta SHA256. Confrontarla con:

   ```bash
   podman exec sqlnav-ssh sh -c 'for k in /etc/ssh/ssh_host_*_key.pub; do ssh-keygen -lf "$k"; done'
   ```

   Scegliere *Considera affidabile e connetti* → "Connessione riuscita".
3. *Salva*, chiudere SQLNav, riaprirlo, aprire la connessione: non deve
   chiedere password né conferme.
4. Controlli:
   - KWalletManager (`kwalletmanager5`): portafoglio *kdewallet* ▸ cartella *SQLNav*;
   - `ssh-keygen -F '[127.0.0.1]:12222'` trova la chiave salvata.
5. Chiave cambiata (facoltativo). Le chiavi del server di prova sono fisse
   (generate nella build dell'immagine), quindi si simula il cambio
   sostituendo in `known_hosts` la chiave salvata con un'altra:

   ```bash
   ssh-keygen -R '[127.0.0.1]:12222' && echo "[127.0.0.1]:12222 $(cut -d' ' -f1,2 dev/data/ssh/id_test.pub)" >> ~/.ssh/known_hosts
   ```

   Riaprendo la connessione, SQLNav deve **rifiutarla** con l'avviso
   "la chiave host SSH … è cambiata".

Pulizia:

```bash
ssh-keygen -R '[127.0.0.1]:12222'
```

La connessione si elimina da SQLNav (*Connessione ▸ Elimina connessione*),
che rimuove anche le password dal portachiavi.

**Alternativa senza toccare la configurazione reale:** anteporre
`XDG_CONFIG_HOME=/tmp/sqlnav-test` al comando di avvio isola
`connections.json`; KWallet e `~/.ssh/known_hosts` restano invece quelli reali.

## 2. Griglia dati (fase 3)

Da fare **solo sui DB di prova** (container o file SQLite di `dev/data/`).
Per tornare ai dati di partenza dopo la prova:

- SQLite: `scripts/build.sh` rigenera `dev/data/sqlnav_test.sqlite`;
- server: `dev/testdb.sh reset`. ⚠️ È **distruttivo**: rimuove container e
  volumi di prova e li ricrea da capo. In alternativa, senza toccare i volumi,
  annullare a mano le singole modifiche.

1. Aprire una connessione di prova e fare doppio clic su una tabella (o
   *Apri tabella* dal menu contestuale): si apre la scheda
   `tabella@database (connessione)`. In basso compare la query eseguita, nella
   barra di stato "N record nella pagina 1".
2. Pagine: ⚙ ▸ *100 record per pagina*, poi pagina successiva/ultima. Con
   *Tutti i record* la griglia si riempie a blocchi; *Interrompi* ferma la
   lettura.
3. Filtro: pulsante *Filtro*, una o più condizioni, *Applica filtro*. La query
   in basso mostra la `WHERE`. Menu della cella ▸ *Filtra per questo valore*.
4. Ordinamento: menu dell'intestazione di colonna ▸ *Ordine crescente*, o
   pannello *Ordina* per più colonne.
5. Modifiche: cambiare una cella (doppio clic), *Imposta NULL* (Ctrl+0),
   *Aggiungi record* (Ctrl+Ins), *Elimina record* (Ctrl+Canc). Le celle e le
   righe cambiate si colorano e il titolo della scheda prende un `*`.
6. *Applica modifiche* (Ctrl+S): compare l'anteprima con `BEGIN`, le
   istruzioni e `COMMIT`. *Applica* le esegue; la pagina viene riletta.
7. Errore voluto: impostare NULL in una colonna NOT NULL e applicare. In alto
   compare l'errore con l'istruzione fallita; nessuna modifica è applicata e
   la griglia conserva le modifiche, da correggere o scartare.
8. Editor del valore (doppio clic su un BLOB, o *Editor valore…*): schede
   Testo, JSON (*Formatta*), Esadecimale, Immagine; *Carica da file…* con
   un'immagine PNG o JPEG, poi applicare e riaprire.
9. Vista Form (pulsante in basso a destra): un campo per colonna, ▲▼ o
   Alt+↑/↓ per cambiare record.
10. Chiudere la scheda con modifiche non applicate: SQLNav chiede se
    applicarle o scartarle.
11. Attivare **Salva al cambio record** (barra in alto, accanto a *Scarta
    modifiche*). Modificare una cella e spostarsi su un'altra riga: la
    modifica si salva subito (il colore sparisce). *Elimina record* chiede
    conferma ed elimina subito. Una riga nuova si inserisce lasciandola.
    Con l'interruttore disattivo si torna al comportamento dei punti 5–6.

## 3. Editor SQL (fase 4)

Da fare **solo sui DB di prova**. Gli script che modificano dati vanno
provati su tabelle create apposta (es. `CREATE TABLE prova_query …`), da
eliminare alla fine con `DROP TABLE prova_query` (comando distruttivo, ma
solo sulla tabella di prova).

1. Selezionare un database di prova nel navigatore e premere **Nuova query**
   (Ctrl+Y): si apre `Query 1@database (connessione)`, con le combo già
   impostate.
2. Scrivere due o tre `SELECT` separate da `;` e premere **Esegui** (Ctrl+R):
   una scheda *Risultato N* per ogni SELECT; *Messaggi* riporta istruzione,
   esito, record e tempo; la barra di stato il riepilogo.
3. Cursore su una istruzione ▸ Ctrl+Invio: si esegue solo quella. Selezionare
   del testo ▸ *Esegui selezione* (Ctrl+Maiusc+R).
4. Errore voluto (`SELECT * FROM tabella_inesistente;` tra due SELECT):
   l'esecuzione si ferma e *Messaggi* mostra l'errore. Con *Esegui ▾ ▸
   Continua in caso di errore* prosegue.
5. Query lunga: su PostgreSQL `SELECT pg_sleep(30);`, su MySQL/MariaDB
   `SELECT SLEEP(30);` ▸ **Interrompi**: si ferma subito. Durante l'attesa il
   navigatore e le schede dati restano utilizzabili.
6. **Explain** (Ctrl+Maiusc+X) su una SELECT con JOIN: il piano compare come
   risultato.
7. Completamento: scrivere `SELECT o.` con `FROM ordini o` nella stessa
   istruzione: dopo il punto compaiono le colonne di `ordini` con il tipo.
   Ctrl+Spazio riapre il popup.
8. **Formatta SQL** (Ctrl+Maiusc+F) su una query su una riga, poi **Comprimi
   SQL**; Ctrl+Z annulla ciascuna in un passo.
9. Pannello **Snippet**: doppio clic su *SELECT … JOIN*: il modello si
   inserisce con i campi da compilare (Tab per passare al successivo). Menu
   ▸ *Nuovo snippet…* con un testo selezionato; riaprendo una query lo
   snippet c'è ancora.
10. Pannello **Cronologia**: le istruzioni eseguite, con esito; doppio clic
    le reinserisce nell'editor.
11. Isolamento: in una query `CREATE TEMPORARY TABLE t_tmp (x INT);`, in
    un'altra `SELECT * FROM t_tmp;` ▸ errore "tabella inesistente".
12. *Salva* (Ctrl+S) su un file `.sql`, chiudere la scheda, *Apri file SQL…*
    (Ctrl+O). Chiudere una query modificata: SQLNav chiede se salvarla.

## 4. Modalità chiara e scura

1. Primo avvio (nessuna impostazione): SQLNav usa lo schema di colori di
   Plasma. Cambiare schema in *Impostazioni di sistema ▸ Colori*: SQLNav lo
   segue senza riavvio.
2. **Impostazioni ▸ Configura SQLNav… ▸ Aspetto ▸ Scura ▸ Applica**: la finestra
   diventa scura subito. Controllare:
   - icone del navigatore, della barra e del pannello snippet leggibili;
   - DDL nel pannello informazioni ed editor SQL con colori scuri;
   - griglia dati con modifiche: righe eliminate, celle modificate e `(NULL)`
     distinguibili;
   - pannello *Generale* senza selezione: logo con la scritta "SQL" chiara.
3. **Chiara ▸ OK**, poi chiudere e riaprire SQLNav: resta chiara anche se il
   sistema è scuro. **Segui lo schema di colori del sistema** torna al
   comportamento del punto 1.
4. Avvio dal menu di Plasma (dopo `cmake --install`): l'icona è la barca con il
   database (`it.lucamaroglio.sqlnav`), anche nella barra delle applicazioni.

## 5. Dump ed esecuzione di file SQL (fase 5)

Solo sui database di prova (container Podman o file SQLite di prova).

1. Navigatore ▸ clic destro su `sqlnav_test` (MariaDB) ▸ **Dump file SQL ▸
   Struttura e dati…**: il nome proposto è `sqlnav_test.sql`, senza doppia
   estensione. Scegliere il filtro *File SQL compressi*: diventa
   `sqlnav_test.sql.gz`.
2. La finestra di avanzamento mostra oggetti, record ed errori; alla fine
   *Completato correttamente* e la dimensione del file. Durante il dump il
   navigatore resta utilizzabile.
3. Dump di una sola tabella (clic destro su `prodotti`) ▸ *Solo struttura…*:
   il file contiene `CREATE TABLE` e indici, nessun `INSERT`.
4. Creare un database vuoto di prova (per esempio `CREATE DATABASE prova_rt;`
   dalla scheda Query del container), selezionarlo ▸ **File ▸ Esegui file
   SQL…** ▸ scegliere il dump del punto 1 ▸ **Avvia**. La barra avanza, alla
   fine il navigatore mostra le tabelle, le viste, le routine e i trigger;
   i conteggi dei record coincidono con l'originale. Eliminare poi
   `prova_rt`.
5. PostgreSQL: dump di `sqlnav_test` intero, esecuzione in un database vuoto:
   schemi, tipi `ENUM`, sequenze (stesso valore corrente), vista
   materializzata e trigger presenti.
6. Errori: un file con un'istruzione sbagliata a metà. Senza *Continua in
   caso di errore* l'esecuzione si ferma e la scheda *Registro messaggi*
   indica la riga; con l'opzione prosegue e l'elenco mostra tutti gli
   errori (doppio clic: istruzione completa nel registro).
7. **Interrompi** durante un dump lungo: nessun file (né `.part`) resta
   nella cartella.
8. Il file `.sql` prodotto da un dump MySQL si importa anche con il client:
   `mysql -h 127.0.0.1 -P 13306 -u root -p prova_rt < sqlnav_test.sql`
   (le routine sono fra `DELIMITER ;;`).

## 6. Designer di tabelle, viste e routine (fase 6)

Solo sui database di prova (container Podman o file SQLite di prova).

1. Navigatore ▸ clic destro su una tabella ▸ **Progetta tabella**: la scheda
   mostra i campi; *Salva* è disattivato finché non si cambia qualcosa.
   L'*Anteprima SQL* di una tabella non modificata dice *Nessuna modifica*.
2. SQLite (copia di `dev/data/sqlnav_test.sqlite`): rinominare un campo,
   aggiungerne uno, spostarlo con le frecce. L'anteprima mostra la
   ricostruzione (`sqlnav_new_…`, `INSERT … SELECT`); *Salva*: i dati ci
   sono ancora e gli indici usano il nuovo nome del campo.
3. MariaDB: in una tabella creata per la prova, cambiare il tipo di un campo
   ed eliminarne un altro ▸ *Salva*: la finestra di conferma elenca il cambio
   di tipo e il campo eliminato. L'anteprima mostra un solo `ALTER TABLE`.
4. PostgreSQL: **Oggetti ▸ Nuova tabella** con uno schema selezionato:
   aggiungere campi, una chiave esterna verso una tabella proposta
   nell'elenco e un indice; *Salva* chiede il nome se manca. La tabella
   compare subito nel navigatore.
5. Un errore del server (per esempio una chiave esterna verso un campo di
   tipo diverso) compare nella barra rossa con l'istruzione fallita; su
   PostgreSQL e SQLite nulla cambia (transazione).
6. Doppio clic su una funzione PostgreSQL: l'editor mostra il `CREATE OR
   REPLACE`; modificare il corpo ▸ *Salva*. Su MySQL, salvare una procedura
   con un errore di sintassi: il messaggio dice che la definizione
   precedente è ancora in vigore, e la procedura funziona come prima.
7. Chiudere una scheda di designer con modifiche: la domanda *Salva /
   Scarta / Annulla*.
