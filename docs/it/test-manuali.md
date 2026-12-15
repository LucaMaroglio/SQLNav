# SQLNav — Test manuali nella GUI

Verifiche che i test automatici non coprono, da fare a mano su Linux con
Plasma 6 e su macOS (differenze e prove specifiche nella [sezione 13](#13-macos)).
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
   - KWalletManager: portafoglio *kdewallet* ▸ cartella *SQLNav*;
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

## 2. Griglia dati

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
   Durante la modifica di una cella Invio, ↑, ↓, Tab e Maiusc+Tab confermano il
   valore e chiudono l'editor (↑, ↓ e Tab passano alla cella vicina); ← e →
   si muovono nel testo; Esc annulla.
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

## 3. Editor SQL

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
13. Transazione aperta: eseguire `BEGIN;` e un `UPDATE` su una tabella di
    prova, poi chiudere la scheda. Un messaggio avvisa che le modifiche non
    confermate andranno perse, con *Annulla* predefinito: la scheda resta
    aperta. Lo stesso avviso compare chiudendo la connessione o il programma;
    dopo `COMMIT;` o `ROLLBACK;` non compare più.
14. Keep-alive (MariaDB o MySQL di prova): nella connessione impostare
    *Intervallo keep-alive* a 5 secondi, aprire una query ed eseguire
    `SET SESSION wait_timeout = 15;`. Dopo un minuto `SELECT 1;` funziona
    ancora; con l'intervallo a 0 il server chiude la connessione.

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

## 5. Dump ed esecuzione di file SQL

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
9. PostgreSQL, tabella partizionata di prova: il registro del dump avvisa che
   le partizioni sono scritte come tabelle normali e che la tabella madre
   sarà vuota; lo stesso avviso è nel file (`-- WARNING:`). Eseguendo il file
   in un database vuoto non ci sono errori e ogni riga compare una volta sola.

## 6. Designer di tabelle, viste e routine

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

## 7. Copia di tabelle per trascinamento

Solo sui database di prova. Come destinazione usare un database o uno schema
creato per la prova (es. `CREATE SCHEMA prova_copia` in PostgreSQL, oppure un
file SQLite vuoto): la sostituzione **elimina** le tabelle già presenti.

1. Navigatore: selezionare con Ctrl+clic `clienti`, `ordini` e
   `righe_ordine` del database `sqlnav_test` di MariaDB e trascinarle sullo
   schema di prova di PostgreSQL (o sul suo nodo *Tabelle*). Al rilascio
   compare il menu *Copia struttura e dati* / *Copia solo la struttura* /
   *Annulla*; il cursore deve indicare una copia, non uno spostamento.
2. *Copia struttura e dati*: la finestra di avanzamento conta tabelle e
   record; il registro elenca ciò che non si è potuto copiare (trigger di un
   altro motore, chiavi esterne verso tabelle non copiate). Alla fine le
   tabelle compaiono nel navigatore senza aggiornare a mano.
3. Ripetere il trascinamento: la finestra elenca le tabelle già presenti e
   chiede *Sostituisci* / *Salta* / *Annulla*. *Salta*: nulla cambia;
   *Sostituisci*: le tabelle vengono ricreate.
4. Trascinare una tabella sul suo stesso database: la copia si chiama
   `<tabella>_copy` (poi `_copy2`…), con gli stessi dati.
5. Rilasciare su una connessione o su un database PostgreSQL (non su uno
   schema): il rilascio non è permesso.
6. Durante una copia lunga, *Interrompi*: la tabella in corso non riceve
   dati parziali (transazione annullata).
7. Scheda **Oggetti** (database selezionato nel navigatore): Ctrl+clic e
   Maiusc+clic selezionano più tabelle; trascinarle su un database di prova
   di un'altra connessione nel navigatore apre lo stesso menu di copia.
   Trascinare tabelle dal navigatore nella scheda Oggetti di un altro
   database (anche vuoto) copia in quel database; dallo stesso database il
   rilascio non è permesso.
8. Tasto destro su più tabelle nella scheda Oggetti: *Apri tabelle*,
   *Elimina tabelle*, *Svuota tabelle*, *Duplica tabelle ▸ Struttura e dati /
   Solo struttura*, *Dump*. Tasto destro su un'area vuota: *Nuovo*, *Nuova
   query*, *Dump* del database. La toolbar sopra la lista offre *Apri*,
   *Progetta*, *Nuovo*, *Elimina*, *Importa*, *Esporta* e *Aggiorna* per la
   stessa selezione.
9. **Distruttivo, solo su tabelle di prova:** *Svuota tabelle* chiede
   conferma con l'elenco e lascia la struttura; **Canc** sulla selezione
   chiede conferma ed elimina. Con una tabella padre e una figlia (chiave
   esterna) selezionate insieme l'eliminazione riesce in qualunque ordine;
   una tabella usata da una vista PostgreSQL non selezionata non si elimina e
   l'errore compare nell'elenco. Canc in una griglia dati o nell'editor SQL
   non elimina tabelle.

## 8. Importazione ed esportazione guidate

Solo sui database di prova. Per l'import usare una tabella di prova o un nome
nuovo: *Elimina* e *Copia* **eliminano record**.

1. Selezionare `clienti` e `prodotti` nella scheda Oggetti (MariaDB
   `sqlnav_test`) ▸ *Esporta* nella toolbar (o tasto destro ▸ *Esportazione
   guidata…*): le due tabelle sono già spuntate.
   Formato CSV, cartella di prova con *Cambia…*, *Continua* fino all'avvio,
   *Avvia*: due file con 500 e 120 record; il registro riporta le dimensioni.
2. Ripetere *Avvia*: si chiede di sostituire i file; *Annulla* non scrive.
   Con *Accoda ai file di destinazione* i record si aggiungono senza un secondo titolo.
3. Formato Testo: delimitatore Tabulazione; ordine della data GMA con `/` e
   simbolo decimale `,` → date `04/12/2026` e importi con la virgola. JSON:
   le opzioni del testo sono disattivate.
   XML: un `<RECORD>` per riga, NULL omessi. Excel (`.xlsx`): il file si apre
   in LibreOffice Calc o Excel, con le date come date e i numeri come numeri;
   *Accoda ai file di destinazione* e la codifica sono disattivati.
4. Pagina dei campi: togliere *Tutti i campi* e scegliere due campi; con
   nessun campo *Continua* resta disattivato.
5. *Strumenti ▸ Importazione guidata…* sul database di prova: CSV, *Aggiungi
   file…* con il `clienti.csv` del punto 1. La tabella proposta è `clienti`;
   la corrispondenza dei campi è per nome con `id` chiave primaria.
6. Cambiare la destinazione in un nome nuovo (`clienti_import`): colonna
   *Nuova* = Sì; *Accoda*: la tabella viene creata e compare nel navigatore.
7. Su `clienti_import`, *Accoda/Aggiorna* con un file modificato: i record
   con la stessa chiave si aggiornano, i nuovi si aggiungono; i contatori lo
   mostrano. Togliendo la chiave primaria la pagina della modalità non
   prosegue.
8. **Distruttivo, solo su tabelle di prova:** *Elimina* e *Copia* chiedono
   conferma con l'elenco delle tabelle; *Annulla* non cambia niente.
9. Import di un file `.xlsx` (anche salvato da LibreOffice) e di un `.xml`:
   la pagina delle opzioni propone il foglio o l'elemento del record; i campi
   compaiono **nell'ordine del file**, non in ordine alfabetico, anche con un
   JSON i cui oggetti hanno le chiavi in disordine alfabetico.
10. Un file con una chiave doppia, senza *Continua in caso di errore*: il
   registro dice che la tabella non è cambiata; con l'opzione il record
   rifiutato si conta fra gli errori e gli altri entrano.

## 9. Monitor del server

Solo sui container di prova. **Termina processo chiude una connessione
altrui: è un'operazione invasiva**; per provarla aprire una connessione di
prova (es. `podman exec -it sqlnav-mariadb mariadb -u sqlnav -p sqlnav_test`)
e terminare quella. In sola lettura bastano i punti 1–3.

1. *Strumenti ▸ Monitor del server ▸ MySQL / MariaDB…*: spuntare MariaDB e
   MySQL 8 (se chiuse si aprono); l'elenco mostra i processi dei due server,
   quello del monitor in corsivo.
2. Schede *Variabili* e *Stato*; il filtro `max_conn` lascia le righe che lo
   contengono. Aggiornamento automatico ogni 5 s: la barra di stato lo dice e
   i tempi crescono; riaprendo il monitor la scelta resta.
3. Tasto destro su un processo ▸ *Fissa in cima ▸ Sempre in cima*: la riga
   resta in alto anche ordinando per colonna; *Annulla tutti* la rilascia.
4. **Invasivo:** selezionare il processo della connessione di prova ▸
   *Termina processo…* ▸ conferma: il processo sparisce e il client di prova
   perde la connessione. Il processo del monitor non si può terminare.
5. Stessi passi con *PostgreSQL…* sul container PostgreSQL.

## 10. Utenti e privilegi

Solo sui container di prova, con un nome di utente nuovo (es. `prova_ui`):
**creare, modificare ed eliminare utenti cambia i permessi del server.** Su
MySQL/MariaDB serve una connessione come `root` (l'utente `sqlnav` non legge
`mysql.user`); per la sola lettura basta aprire l'elenco.

1. Scheda Oggetti ▸ *Utenti* sulla connessione PostgreSQL: elenco dei ruoli
   con le colonne degli attributi; la ricerca filtra.
2. *Nuovo utente*: nome `prova_ui`, password e conferma; *Attributi del
   ruolo* ▸ *Può accedere*; *Privilegi sugli oggetti* ▸ *Aggiungi
   privilegio…* ▸ Tabella `anagrafiche.clienti` ▸ Select. *Anteprima SQL*
   mostra `CREATE ROLE` e i `GRANT` con la password mascherata; *Salva*.
3. Accesso con `psql -h localhost -p 15432 -U prova_ui sqlnav_test`: `SELECT`
   su `anagrafiche.clienti` riesce, su `vendite.ordini` no.
4. Togliere Select e salvare: l'anteprima mostra il `REVOKE`. Due password
   diverse: il salvataggio non parte.
5. Su MariaDB come `root`: nuovo utente `prova_ui`@`%`, limiti in
   *Avanzate*, privilegio sul database `sqlnav_test`; salvare e verificare
   con `SHOW GRANTS FOR 'prova_ui'@'%'`.
6. **Distruttivo:** *Elimina utente…* su `prova_ui` ▸ conferma: l'utente
   sparisce dall'elenco e dal server.

## 11. Flatpak su Plasma 6 e Plasma 5

Pacchetto creato con `scripts/flatpak.sh --bundle` (vedi
[packaging.md](packaging.md)). Le connessioni del Flatpak sono separate da quelle della build nativa.

1. Plasma 5: copiare `SQLNav-<versione>.flatpak` sul sistema, poi
   `flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo`
   e `flatpak install --user SQLNav-<versione>.flatpak` (scarica anche il runtime
   KDE 6.11, circa 400 MB).
2. Avvio dal menu delle applicazioni (*Sviluppo ▸ SQLNav*) e con
   `flatpak run it.lucamaroglio.sqlnav`: finestra nella lingua del sistema, icone, tema
   chiaro/scuro del sistema; *Aiuto ▸ Informazioni* elenca le librerie.
3. Nuove connessioni verso i container di prova (da un'altra macchina servono
   l'indirizzo di quella che li esegue e le porte aperte): MariaDB, MySQL 8
   (autenticazione `caching_sha2_password`), PostgreSQL; un file SQLite
   nella home (anche la scrittura, che crea `-journal` accanto al file).
4. *Salva la password*: su Plasma 5 la password va in KWallet 5 (al primo
   accesso KWallet chiede di autorizzare l'applicazione); dopo un riavvio
   del programma la connessione si apre senza chiedere la password.
5. Tunnel SSH verso `sqlnav-ssh` con chiave in `~/.ssh` e con l'agente SSH;
   la conferma della chiave dell'host aggiorna `~/.ssh/known_hosts`.
6. Dump in un file `.sql.gz` nella home ed esecuzione dello stesso file;
   esportazione XLSX e importazione.
7. Disinstallazione: `flatpak uninstall --user it.lucamaroglio.sqlnav`
   (senza `--delete-data` le connessioni restano in
   `~/.var/app/it.lucamaroglio.sqlnav/`).

## 12. Sincronizzazione della struttura, diagramma ER, generatore di query

**Solo sui container di prova.** La sincronizzazione esegue `ALTER`, `CREATE` e
(se selezionati) `DROP` sulla **destinazione**: scegliere sempre come
destinazione uno schema o database di prova creato apposta.

Preparazione (PostgreSQL, sola scrittura su schemi nuovi):
`podman exec -i sqlnav-postgres psql -U sqlnav -d sqlnav_test` e creare due schemi
`prova_a` e `prova_b` con qualche tabella diversa, una vista e una funzione.

1. *Strumenti ▸ Sincronizzazione struttura…*: origine `prova_a`, destinazione
   `prova_b`; *Scambia origine e destinazione* inverte i lati; con origine = destinazione *Confronta*
   resta disabilitato.
2. *Confronta*: i gruppi mostrano i conteggi; gli oggetti da eliminare non sono
   spuntati. Selezionando un oggetto, il DDL dei due lati è affiancato con le
   righe diverse colorate; *Raggruppa per tipo di oggetto* cambia l'albero.
3. *Distribuisci*: lo script si legge e (menu) si modifica o si apre
   nell'editor di query. ⚠️ *Esegui* modifica `prova_b`. Il registro deve
   chiudersi con `--Fine--` e 0 errori; *Riconfronta* deve mostrare solo
   *Nessuna operazione*.
4. Vista ER: scheda Oggetti, categoria Tabelle, pulsante *Diagramma ER* (in alto
   a destra). Spostare un riquadro, chiudere e riaprire SQLNav: la posizione
   resta. Doppio clic apre la tabella; il menu contestuale è quello della
   lista; la ricerca attenua le altre tabelle; Ctrl+rotellina e la panoramica
   funzionano; *Esporta come immagine…* salva un PNG. Nessuna modifica al
   database.
5. Query builder: scheda Query ▸ *Generatore di query*. Trascinare due tabelle
   collegate dall'albero, spuntare alcune colonne, trascinare la colonna della
   chiave esterna sulla chiave primaria dell'altra tabella; tasto destro sulla
   linea ▸ *Preserva*. Scrivere una condizione in WHERE, aggiungere un campo in
   ORDER BY, controllare *Anteprima SQL*, poi OK: la query va nell'editor
   (Ctrl+Z la toglie) e si esegue.
6. Pulizia (⚠️ distruttivo, solo sugli schemi di prova):
   `DROP SCHEMA prova_a CASCADE; DROP SCHEMA prova_b CASCADE;`

## 13. macOS

Pacchetto creato con `scripts/macos-package.sh` (vedi [packaging.md](packaging.md)). Le sezioni
1–10 e 12 valgono anche su macOS, con queste differenze:

| Linux | macOS |
|---|---|
| Ctrl | ⌘ |
| Canc (oggetto), Ctrl+Canc (record) | ⌘⌫ |
| Ctrl+Ins | ⌘I |
| KWallet | Portachiavi, app *Accesso Portachiavi* |
| `~/.config/sqlnav/` | `~/Library/Preferences/sqlnav/` |
| *Impostazioni ▸ Configura SQLNav…* | *SQLNav ▸ Impostazioni…* (⌘,) |

`XDG_CONFIG_HOME` non ha effetto: per isolare la configurazione si avvia
l'eseguibile con `CFFIXED_USER_HOME=/tmp/sqlnav-test HOME=/tmp/sqlnav-test`.

1. Copiare il `.dmg` con AirDrop o scaricarlo dal browser (così macOS mette la
   quarantena), trascinare SQLNav in *Applicazioni*: al primo avvio macOS lo
   blocca; seguire i passaggi di [packaging.md](packaging.md). Dalla volta dopo basta il doppio
   clic.
2. Icona nitida in Finder, Dock e Launchpad; menu e finestre nella lingua del Mac.
3. Menu *Modifica* sempre attivo. ⌘C, ⌘V, ⌘X, ⌘Z, ⇧⌘Z e ⌘A, da tastiera e dal menu,
   in un campo *Cerca* e nell'editor SQL; ⌘F nell'editor. ⌘C in una griglia copia le
   celle selezionate.
4. Editor SQL: ⌘⌫ cancella fino a inizio riga, ⌥⌫ la parola. Nell'albero ⌘⌫ chiede
   conferma prima di eliminare l'oggetto.
5. ⌘W chiude la scheda. Con un messaggio aperto *SQLNav ▸ Esci* è disattivato e
   *Dock ▸ Esci* non chiude l'app.
6. Clic destro sull'icona nel Dock: *Nuova connessione* e *Nuova query*.
7. Finder: *Apri con ▸ SQLNav* su un file `.sql` e su un file SQLite di prova.
8. Connessione con *Salva la password*: la voce compare nel Portachiavi e alla
   riapertura la password non viene chiesta.
9. Tema chiaro e scuro dalle Impostazioni di Sistema, con l'app aperta.
10. macOS 15 o successivo: il primo collegamento a un server della rete locale
    chiede il permesso.

Su un Mac senza ambiente di sviluppo si usa il kit di
`packaging/macos/build-test-kit.sh`.

## 14. Database del server

Solo sui server di prova (container Podman); per MySQL e MariaDB serve l'utente
`root`. Le stesse voci stanno nel menu *File*.

1. Tasto destro su una connessione aperta: *Nuova connessione* sta prima di
   *Modifica connessione…* e *Nuovo database…* prima di *Nuova query*. A
   connessione chiusa *Nuovo database…* è disattivata; con SQLite non compare.
2. *Nuovo database…*: nome `prova_db`, set di caratteri `utf8mb4`; l'elenco delle
   collazioni mostra solo quelle del set scelto. Con OK il database compare
   nell'albero, selezionato. Con un nome già usato la finestra resta aperta e
   mostra l'errore del server.
3. Tasto destro sul database ▸ *Modifica database…*: con MySQL e MariaDB si
   cambiano set di caratteri e collazione, con PostgreSQL nome e proprietario.
   Una scheda query aperta su un database PostgreSQL rinominato passa al nome
   nuovo.
4. ⚠️ **Distruttivo, solo su `prova_db`:** *Elimina database…* chiede conferma (il
   pulsante predefinito è *Annulla*), elimina il database e chiude le sue schede
   di dati e progettazione.
5. *Modifica* ed *Elimina* sono disattivate per `mysql`, `information_schema`,
   `performance_schema` e `sys`. Con PostgreSQL il database indicato nella
   connessione non si elimina: compare un messaggio che lo spiega.

## 15. Aggiornamenti

Serve un pacchetto con una versione precedente a quella pubblicata su GitHub.

1. Avvio: la finestra principale è subito utilizzabile; dopo qualche secondo compare
   *Aggiornamento software*, che non blocca il resto e non toglie il fuoco.
2. *Scarica e aggiorna*: barra, quantità scaricata e indicatore animato.
   *Interrompi* torna alla proposta; *Continua in background* nasconde la finestra,
   che ricompare alla fine.
3. *Più tardi*: si continua a lavorare; all'apertura successiva parte la nuova
   versione (*Aiuto ▸ Informazioni*; su macOS menu *SQLNav*).
4. *Riavvia ora* con una query modificata: chiede se salvare; annullando, l'app
   resta aperta.
5. Senza rete: all'avvio nessun messaggio; *Controlla aggiornamenti…* mostra l'errore.
6. Con la versione più recente: *Controlla aggiornamenti…* risponde che SQLNav è
   aggiornato.

## 16. Importazione ed esportazione delle connessioni

Con connessioni di prova e password finte: un file esportato con le password
permette a chiunque di ricavarle.

1. *File ▸ Esporta connessioni…*: la finestra chiede il formato, *SQLNav (.json)* o
   *Navicat (.ncx)*, e se includere le password salvate (di norma no). Poi si sceglie
   il file; se esiste già viene chiesta conferma.
2. *File ▸ Importa connessioni…*: il formato si riconosce dal contenuto, anche se
   l'estensione è diversa. Con un altro tipo di file compare un errore e non viene
   importato nulla.
3. File `.ncx` esportato da Navicat **con** le password: le connessioni MySQL,
   MariaDB, PostgreSQL e SQLite compaiono nell'albero, il messaggio finale elenca
   quelle escluse (es. SQL Server). Aprendo una connessione la password non viene
   chiesta.
4. File `.ncx` esportato **senza** password: la password viene chiesta all'apertura.
5. File `.ncx` esportato da SQLNav: importarlo in Navicat e controllare host, porta,
   utente, SSL, tunnel SSH e password.
6. `connections.json` non contiene password neanche dopo l'importazione.

Le password di Navicat 11 e precedenti hanno un'altra codifica: la connessione viene
importata e un avviso chiede di reinserire la password. Nel formato di Navicat non ci
sono gruppi, ambienti, timeout ed elenchi dei database.

## 17. Console

1. *Strumenti ▸ Console* (Ctrl+Maiusc+T, ⌘⇧T su macOS): sotto le schede si apre un
   terminale con la shell dell'utente, nella cartella home. La stessa voce o la ✕ lo
   nasconde; riaprendolo la shell è quella di prima. `exit` chiude il pannello.
2. Trascinare il bordo del pannello: `stty size` mostra le nuove misure. Provare un
   programma a schermo intero (`htop`, `vim`, `less`).
3. Ctrl+C interrompe il comando in corso; Canc e F5 vanno alla shell e non agiscono sul
   navigatore. Copia e incolla: Ctrl+Maiusc+C/V, ⌘C/⌘V su macOS, menu contestuale.
4. macOS: `@`, `#`, `[`, `]` e `~` con il tasto ⌥ e le lettere accentate compaiono
   correttamente; i programmi di Homebrew si trovano.
5. Flatpak: `hostname` e `which psql` rispondono come nel terminale del sistema. Senza il
   permesso `org.freedesktop.Flatpak` un avviso dice che la shell è dentro la sandbox.
6. Con un comando in corso (`sleep 60`) chiudere SQLNav: chiede conferma, con *Annulla*
   predefinito (non nel Flatpak, dove il comando si interrompe senza domanda).
