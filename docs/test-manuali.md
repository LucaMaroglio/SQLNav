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
