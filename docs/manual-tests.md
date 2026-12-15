# SQLNav — Manual GUI tests

Checks that the automated tests do not cover, to be performed by hand on Linux
with Plasma 6 and on macOS (differences and specific checks in
[section 13](#13-macos)). They all use the **test databases** of `dev/testdb.sh`.

## 1. Passwords in the keychain (KWallet) and unknown SSH key

**What it changes on the system** (all reversible, see "Cleanup"):

- `~/.config/sqlnav/connections.json`: connection profiles (without passwords);
- KWallet, *SQLNav* folder: entries `<uuid>/password` and `<uuid>/ssh`;
- `~/.ssh/known_hosts`: one line for `[127.0.0.1]:12222` (test SSH server).

Start:

```bash
dev/testdb.sh up
```

```bash
scripts/build.sh --no-tests --run
```

When starting the debug executable without the script, on KDE neon the
`LD_PRELOAD` variable set by the session (`neon_qtwebengine_shim.so`) must be
removed, otherwise ASan stops with "ASan runtime does not come first":

```bash
env -u LD_PRELOAD build/debug/bin/sqlnav
```

Steps:

1. *File ▸ New Connection ▸ MariaDB…*
   - General: host `sqlnav-mariadb`, port `3306`, user `sqlnav`,
     password `sqlnav_test_pw`, ☑ Save password.
   - SSH Tunnel: ☑ Connect through an SSH tunnel, host `127.0.0.1`, port
     `12222`, user `sqlnav`, Password authentication, password
     `sqlnav_ssh_pw`, ☑ Save.
2. *Test Connection*: the **"Unknown SSH Host Key"** dialog must appear,
   with the SHA256 fingerprint. Compare it with:

   ```bash
   podman exec sqlnav-ssh sh -c 'for k in /etc/ssh/ssh_host_*_key.pub; do ssh-keygen -lf "$k"; done'
   ```

   Choose *Trust and Connect* → "Connection successful".
3. *Save*, close SQLNav, start it again, open the connection: it must not
   ask for passwords or confirmations.
4. Checks:
   - KWalletManager: wallet *kdewallet* ▸ folder *SQLNav*;
   - `ssh-keygen -F '[127.0.0.1]:12222'` finds the saved key.
5. Changed key (optional). The keys of the test server are fixed (generated
   when the image is built), so the change is simulated by replacing the
   saved key in `known_hosts` with another one:

   ```bash
   ssh-keygen -R '[127.0.0.1]:12222' && echo "[127.0.0.1]:12222 $(cut -d' ' -f1,2 dev/data/ssh/id_test.pub)" >> ~/.ssh/known_hosts
   ```

   When the connection is opened again, SQLNav must **refuse** it with the
   warning "the SSH host key … has changed".

Cleanup:

```bash
ssh-keygen -R '[127.0.0.1]:12222'
```

Delete the connection in SQLNav (*Connection ▸ Delete Connection*), which
also removes the passwords from the keychain.

**Alternative that leaves the real configuration alone:** prefixing the start
command with `XDG_CONFIG_HOME=/tmp/sqlnav-test` isolates `connections.json`;
KWallet and `~/.ssh/known_hosts` are still the real ones.

## 2. Data grid

Only on the **test databases** (containers or the SQLite file in
`dev/data/`). To go back to the initial data after the test:

- SQLite: `scripts/build.sh` regenerates `dev/data/sqlnav_test.sqlite`;
- servers: `dev/testdb.sh reset`. ⚠️ It is **destructive**: it removes the
  test containers and volumes and recreates them from scratch.
  Alternatively, without touching the volumes, undo the single changes by
  hand.

1. Open a test connection and double-click a table (or *Open Table* in the
   context menu): the `table@database (connection)` tab opens. The executed
   query is shown at the bottom, the status bar says "N records in page 1".
2. Paging: ⚙ ▸ *100 records per page*, then next/last page. With *All
   records* the grid fills in blocks; *Stop* interrupts the reading.
3. Filter: *Filter* button, one or more conditions, *Apply Filter*. The query
   at the bottom shows the `WHERE`. Cell menu ▸ *Filter by This Value*.
4. Sorting: column header menu ▸ *Sort Ascending*, or the *Sort* panel for
   several columns.
5. Changes: edit a cell (double click), *Set to NULL* (Ctrl+0), *Add Record*
   (Ctrl+Ins), *Delete Record* (Ctrl+Del). Changed cells and rows are
   colored and the tab title gets a `*`.
   While editing a cell, Enter, ↑, ↓, Tab and Shift+Tab confirm the value and
   close the editor (↑, ↓ and Tab move to the adjacent cell); ← and → move
   within the text; Esc cancels.
6. *Apply Changes* (Ctrl+S): the preview shows `BEGIN`, the statements and
   `COMMIT`. *Apply* runs them; the page is read again.
7. Intentional error: set NULL in a NOT NULL column and apply. The error is
   shown at the top with the failed statement; no change is applied and the
   grid keeps the changes, to be fixed or discarded.
8. Value editor (double click on a BLOB, or *Value Editor…*): Text, JSON
   (*Format*), Hexadecimal and Image tabs; *Load from File…* with a PNG or
   JPEG image, then apply and open it again.
9. Form view (button at the bottom right): one field per column, ▲▼ or
   Alt+↑/↓ to change record.
10. Close the tab with unapplied changes: SQLNav asks whether to apply or
    discard them.
11. Turn on **Save on Record Change** (top bar, next to *Discard Changes*).
    Edit a cell and move to another row: the change is saved immediately
    (the color disappears). *Delete Record* asks for confirmation and
    deletes immediately. A new row is inserted when you leave it. With the
    switch off, the behavior of steps 5–6 is back.

## 3. SQL editor

Only on the **test databases**. Scripts that change data must be tried on
tables created for the purpose (e.g. `CREATE TABLE test_query …`), to be
dropped at the end with `DROP TABLE test_query` (a destructive command, but
only on the test table).

1. Select a test database in the browser and press **New Query** (Ctrl+Y):
   `Query 1@database (connection)` opens, with the combo boxes already set.
2. Write two or three `SELECT` statements separated by `;` and press **Run**
   (Ctrl+R): one *Result N* tab per SELECT; *Messages* shows statement,
   outcome, records and time; the status bar a summary.
3. Cursor on a statement ▸ Ctrl+Enter: only that one runs. Select some text
   ▸ *Run Selected* (Ctrl+Shift+R).
4. Intentional error (`SELECT * FROM missing_table;` between two SELECTs):
   execution stops and *Messages* shows the error. With *Run ▾ ▸ Continue on
   error* it goes on.
5. Long query: on PostgreSQL `SELECT pg_sleep(30);`, on MySQL/MariaDB
   `SELECT SLEEP(30);` ▸ **Stop**: it stops at once. While waiting, the
   browser and the data tabs stay usable.
6. **Explain** (Ctrl+Shift+X) on a SELECT with a JOIN: the plan is shown as a
   result.
7. Completion: write `SELECT o.` with `FROM ordini o` in the same statement:
   after the dot the columns of `ordini` are listed with their type.
   Ctrl+Space opens the popup again.
8. **Beautify SQL** (Ctrl+Shift+F) on a one-line query, then **Minify SQL**;
   Ctrl+Z undoes each of them in one step.
9. **Snippets** pane: double-click *SELECT … JOIN*: the template is inserted
   with the fields to fill in (Tab moves to the next one). Menu ▸ *New
   Snippet…* with some selected text; when a query is reopened the snippet
   is still there.
10. **History** pane: the executed statements, with their outcome; a double
    click inserts them again in the editor.
11. Isolation: in one query `CREATE TEMPORARY TABLE t_tmp (x INT);`, in
    another one `SELECT * FROM t_tmp;` ▸ "table does not exist" error.
12. *Save* (Ctrl+S) to a `.sql` file, close the tab, *Open SQL File…*
    (Ctrl+O). Closing a modified query: SQLNav asks whether to save it.
13. Open transaction: run `BEGIN;` and an `UPDATE` on a test table, then
    close the tab. A message warns that the changes not yet committed will be
    lost, with *Cancel* as the default: the tab stays open. The same warning
    appears when closing the connection or the program; after `COMMIT;` or
    `ROLLBACK;` it no longer appears.
14. Keep-alive (test MariaDB or MySQL): set *Keep-alive interval* to 5
    seconds in the connection, open a query and run
    `SET SESSION wait_timeout = 15;`. After one minute `SELECT 1;` still
    works; with the interval set to 0 the server closes the connection.

## 4. Light and dark mode

1. First start (no settings): SQLNav uses the Plasma color scheme. Change
   the scheme in *System Settings ▸ Colors*: SQLNav follows it without a
   restart.
2. **Settings ▸ Configure SQLNav… ▸ Appearance ▸ Dark ▸ Apply**: the window
   turns dark at once. Check:
   - icons of the browser, the toolbar and the snippets pane are readable;
   - DDL in the information pane and SQL editor use dark colors;
   - data grid with changes: deleted rows, modified cells and `(NULL)` are
     distinguishable;
   - *General* pane with no selection: logo with a light "SQL" text.
3. **Light ▸ OK**, then close and reopen SQLNav: it stays light even if the
   system is dark. **Follow the system color scheme** restores the behavior
   of step 1.
4. Start from the Plasma menu (after `cmake --install`): the icon is the boat
   with the database (`it.lucamaroglio.sqlnav`), also in the task manager.

## 5. SQL dump and execution of SQL files

Only on the test databases (Podman containers or test SQLite file).

1. Browser ▸ right click on `sqlnav_test` (MariaDB) ▸ **Dump SQL File ▸
   Structure and Data…**: the proposed name is `sqlnav_test.sql`, without a
   double extension. Choose the *Compressed SQL files* filter: it becomes
   `sqlnav_test.sql.gz`.
2. The progress window shows objects, records and errors; at the end
   *Finished successfully* and the file size. During the dump the browser
   stays usable.
3. Dump of a single table (right click on `prodotti`) ▸ *Structure Only…*:
   the file contains `CREATE TABLE` and indexes, no `INSERT`.
4. Create an empty test database (for example `CREATE DATABASE test_rt;` in
   a Query tab on the container), select it ▸ **File ▸ Execute SQL File…** ▸
   choose the dump of step 1 ▸ **Start**. The progress bar advances; at the
   end the browser shows tables, views, routines and triggers; record
   counts match the original. Then drop `test_rt`.
5. PostgreSQL: dump of the whole `sqlnav_test`, execution in an empty
   database: schemas, `ENUM` types, sequences (same current value),
   materialized view and triggers are present.
6. Errors: a file with a wrong statement in the middle. Without *Continue on
   error* the execution stops and the *Message Log* tab shows the line; with
   the option it goes on and the list shows all the errors (double click:
   full statement in the log).
7. **Stop** during a long dump: no file (nor `.part`) is left in the folder.
8. The `.sql` file produced by a MySQL dump can also be loaded with the
   client: `mysql -h 127.0.0.1 -P 13306 -u root -p test_rt < sqlnav_test.sql`
   (routines are enclosed in `DELIMITER ;;`).
9. PostgreSQL, test partitioned table: the dump log warns that the partitions
   are written as ordinary tables and that the parent table will be empty; the
   same warning is in the file (`-- WARNING:`). Running the file in an empty
   database gives no errors and each row appears only once.

## 6. Table, view and routine designers

Only on the test databases (Podman containers or test SQLite file).

1. Browser ▸ right click on a table ▸ **Design Table**: the tab shows the
   fields; *Save* is disabled until something changes. The *SQL Preview* of
   an unchanged table says *No changes*.
2. SQLite (copy of `dev/data/sqlnav_test.sqlite`): rename a field, add one,
   move it with the arrows. The preview shows the rebuild (`sqlnav_new_…`,
   `INSERT … SELECT`); *Save*: the data is still there and the indexes use
   the new field name.
3. MariaDB: in a table created for the test, change the type of a field and
   delete another one ▸ *Save*: the confirmation lists the type change and
   the deleted field. The preview shows a single `ALTER TABLE`.
4. PostgreSQL: **Objects ▸ New Table** with a schema selected: add fields, a
   foreign key to a table offered in the list and an index; *Save* asks for
   the name if missing. The table appears in the browser at once.
5. A server error (for example a foreign key to a field of a different
   type) appears in the red bar with the failed statement; on PostgreSQL and
   SQLite nothing changes (transaction).
6. Double-click a PostgreSQL function: the editor shows the `CREATE OR
   REPLACE`; change the body ▸ *Save*. On MySQL, save a procedure with a
   syntax error: the message says that the previous definition is still in
   effect, and the procedure works as before.
7. Close a designer tab with changes: the *Save / Discard / Cancel*
   question.

## 7. Copying tables by drag and drop

Only on the test databases. As target use a database or schema created for
the test (e.g. `CREATE SCHEMA test_copy` on PostgreSQL, or an empty SQLite
file): replacing **drops** the tables that already exist.

1. Browser: select with Ctrl+click `clienti`, `ordini` and `righe_ordine` of
   the `sqlnav_test` MariaDB database and drag them onto the PostgreSQL test
   schema (or onto its *Tables* node). On drop the *Copy Structure and Data*
   / *Copy Structure Only* / *Cancel* menu appears; the cursor must show a
   copy, not a move.
2. *Copy Structure and Data*: the progress window counts tables and
   records; the log lists what could not be copied (triggers of another
   engine, foreign keys to tables not copied). At the end the tables appear
   in the browser without a manual refresh.
3. Repeat the drag: the window lists the tables that already exist and asks
   *Replace* / *Skip* / *Cancel*. *Skip*: nothing changes; *Replace*: the
   tables are created again.
4. Drag a table onto its own database: the copy is named `<table>_copy`
   (then `_copy2`…), with the same data.
5. Drop onto a connection or onto a PostgreSQL database (not a schema): the
   drop is not allowed.
6. During a long copy, *Stop*: the table being copied gets no partial data
   (transaction rolled back).
7. **Objects** tab (database selected in the browser): Ctrl+click and
   Shift+click select several tables; dragging them onto a test database of
   another connection in the browser opens the same copy menu. Dragging
   tables from the browser into the Objects tab of another database (even an
   empty one) copies into that database; from the same database the drop is
   not allowed.
8. Right click on several tables in the Objects tab: *Open Tables*, *Delete
   Tables*, *Empty Tables*, *Duplicate Tables ▸ Structure and Data /
   Structure Only*, *Dump*. Right click on an empty area: *New*, *New
   Query*, *Dump* of the database. The toolbar above the list offers *Open*,
   *Design*, *New*, *Delete*, *Import*, *Export* and *Refresh* for the same
   selection.
9. **Destructive, only on test tables:** *Empty Tables* asks for
   confirmation with the list and keeps the structure; **Del** on the
   selection asks for confirmation and drops. With a parent and a child
   table (foreign key) selected together the drop succeeds in any order; a
   table used by a PostgreSQL view that is not selected is not dropped and
   the error appears in the list. Del in a data grid or in the SQL editor
   does not drop tables.

## 8. Import and Export wizards

Only on the test databases. For the import use a test table or a new name:
*Delete* and *Copy* **delete records**.

1. Select `clienti` and `prodotti` in the Objects tab (MariaDB
   `sqlnav_test`) ▸ *Export* in the toolbar (or right click ▸ *Export
   Wizard…*): both tables are already checked. CSV format, test folder with
   *Change…*, *Continue* up to the start page, *Start*: two files with 500
   and 120 records; the log reports their sizes.
2. Repeat *Start*: you are asked whether to replace the files; *Cancel* does
   not write. With *Append to output files* the records are added without a
   second header.
3. Text format: Tab delimiter; date order DMY with `/` and `,` decimal
   symbol → dates like `04/12/2026` and amounts with a comma. JSON: the text
   options are disabled. XML: one `<RECORD>` per row, NULLs omitted. Excel
   (`.xlsx`): the file opens in LibreOffice Calc or Excel, with dates as
   dates and numbers as numbers; *Append to output files* and the encoding
   are disabled.
4. Fields page: uncheck *All fields* and choose two fields; with no field
   *Continue* stays disabled.
5. *Tools ▸ Import Wizard…* on the test database: CSV, *Add Files…* with the
   `clienti.csv` of step 1. The proposed table is `clienti`; fields are
   matched by name with `id` as primary key.
6. Change the target to a new name (`clienti_import`): *New* column = Yes;
   *Append*: the table is created and appears in the browser.
7. On `clienti_import`, *Append/Update* with a modified file: records with
   the same key are updated, new ones are added; the counters show it.
   Without the primary key the mode page does not go on.
8. **Destructive, only on test tables:** *Delete* and *Copy* ask for
   confirmation with the list of tables; *Cancel* changes nothing.
9. Import of an `.xlsx` file (also saved by LibreOffice) and of an `.xml`
   file: the options page offers the sheet or the record element; fields
   appear **in file order**, not alphabetically, also with a JSON file whose
   objects have keys out of alphabetical order.
10. A file with a duplicate key, without *Continue on error*: the log says the
    table did not change; with the option the rejected record is counted
    among the errors and the others go in.

## 9. Server monitor

Only on the test containers. **End Process closes someone else's connection:
it is an invasive operation**; to try it, open a test connection (e.g.
`podman exec -it sqlnav-mariadb mariadb -u sqlnav -p sqlnav_test`) and end
that one. For a read-only check steps 1–3 are enough.

1. *Tools ▸ Server Monitor ▸ MySQL / MariaDB…*: check MariaDB and MySQL 8
   (they are opened if closed); the list shows the processes of both
   servers, the monitor's own in italics.
2. *Variables* and *Status* tabs; the `max_conn` filter keeps the rows that
   contain it. Automatic refresh every 5 s: the status bar says so and the
   times grow; when the monitor is reopened the choice is kept.
3. Right click on a process ▸ *Set Always on Top ▸ Always on Top*: the row
   stays at the top even when sorting by column; *Cancel All* releases it.
4. **Invasive:** select the process of the test connection ▸ *End
   Process…* ▸ confirm: the process disappears and the test client loses the
   connection. The monitor's own process cannot be ended.
5. Same steps with *PostgreSQL…* on the PostgreSQL container.

## 10. Users and privileges

Only on the test containers, with a new user name (e.g. `test_ui`):
**creating, changing and deleting users changes the server's permissions.**
On MySQL/MariaDB a connection as `root` is needed (the `sqlnav` user cannot
read `mysql.user`); for a read-only check opening the list is enough.

1. Objects tab ▸ *Users* on the PostgreSQL connection: list of roles with
   the attribute columns; the search filters them.
2. *New User*: name `test_ui`, password and confirmation; *Role Attributes*
   ▸ *Can Login*; *Object Privileges* ▸ *Add Privilege…* ▸ table
   `anagrafiche.clienti` ▸ Select. *SQL Preview* shows `CREATE ROLE` and the
   `GRANT`s with the password masked; *Save*.
3. Login with `psql -h localhost -p 15432 -U test_ui sqlnav_test`: `SELECT`
   on `anagrafiche.clienti` succeeds, on `vendite.ordini` it does not.
4. Remove Select and save: the preview shows the `REVOKE`. Two different
   passwords: saving does not start.
5. On MariaDB as `root`: new user `test_ui`@`%`, limits in *Advanced*,
   privilege on the `sqlnav_test` database; save and check with
   `SHOW GRANTS FOR 'test_ui'@'%'`.
6. **Destructive:** *Delete User…* on `test_ui` ▸ confirm: the user
   disappears from the list and from the server.

## 11. Flatpak on Plasma 6 and Plasma 5

Package created with `scripts/flatpak.sh --bundle` (see
[packaging.md](packaging.md)). The Flatpak's connections are separate from
those of the native build.

1. Plasma 5: copy `SQLNav-<version>.flatpak` to the system, then
   `flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo`
   and `flatpak install --user SQLNav-<version>.flatpak` (it also downloads
   the KDE 6.11 runtime, about 400 MB).
2. Start from the application menu (*Development ▸ SQLNav*) and with
   `flatpak run it.lucamaroglio.sqlnav`: window in the system language,
   icons, light/dark system scheme; *Help ▸ About SQLNav* lists the
   libraries.
3. New connections to the test containers (from another machine you need
   the address of the host running them and open ports): MariaDB, MySQL 8
   (`caching_sha2_password` authentication), PostgreSQL; an SQLite file in
   the home folder (also writing, which creates `-journal` next to the
   file).
4. *Save password*: on Plasma 5 the password goes to KWallet 5 (on first
   access KWallet asks to authorize the application); after restarting the
   program the connection opens without asking for the password.
5. SSH tunnel to `sqlnav-ssh` with a key in `~/.ssh` and with the SSH agent;
   confirming the host key updates `~/.ssh/known_hosts`.
6. Dump to a `.sql.gz` file in the home folder and execution of the same
   file; XLSX export and import.
7. Removal: `flatpak uninstall --user it.lucamaroglio.sqlnav` (without
   `--delete-data` the connections stay in
   `~/.var/app/it.lucamaroglio.sqlnav/`).

## 12. Structure synchronization, ER diagram, query builder

**Only on the test containers.** Synchronization runs `ALTER`, `CREATE` and
(if selected) `DROP` on the **target**: always choose as target a test schema
or database created for the purpose.

Preparation (PostgreSQL, writing only to new schemas):
`podman exec -i sqlnav-postgres psql -U sqlnav -d sqlnav_test` and create two
schemas `test_a` and `test_b` with some different tables, a view and a
function.

1. *Tools ▸ Structure Synchronization…*: source `test_a`, target `test_b`;
   *Swap source and target* switches the sides; with source = target
   *Compare* stays disabled.
2. *Compare*: the groups show the counts; objects to be dropped are not
   checked. When an object is selected, the DDL of both sides is shown side
   by side with the differing lines colored; *Group by Object Type* changes
   the tree.
3. *Deploy*: the script can be read and (menu) edited or opened in the query
   editor. ⚠️ *Execute* changes `test_b`. The log must end with `--End--`
   and 0 errors; *Recompare* must show only *No operation*.
4. ER view: Objects tab, Tables category, *ER Diagram* button (top right).
   Move a box, close and reopen SQLNav: the position is kept. A double click
   opens the table; the context menu is the same as the list's; the search
   dims the other tables; Ctrl+wheel and the overview work; *Export as
   Image…* saves a PNG. No change to the database.
5. Query builder: Query tab ▸ *Query Builder*. Drag two related tables from
   the tree, check some columns, drag the foreign key column onto the
   primary key of the other table; right click on the line ▸ *Preserve*.
   Write a condition in WHERE, add a field to ORDER BY, check *SQL Preview*,
   then OK: the query goes into the editor (Ctrl+Z removes it) and runs.
6. Cleanup (⚠️ destructive, only on the test schemas):
   `DROP SCHEMA test_a CASCADE; DROP SCHEMA test_b CASCADE;`

## 13. macOS

Package built with `scripts/macos-package.sh` (see [packaging.md](packaging.md)). Sections 1–10
and 12 also apply to macOS, with these differences:

| Linux | macOS |
|---|---|
| Ctrl | ⌘ |
| Delete (object), Ctrl+Delete (record) | ⌘⌫ |
| Ctrl+Ins | ⌘I |
| KWallet | Keychain, *Keychain Access* app |
| `~/.config/sqlnav/` | `~/Library/Preferences/sqlnav/` |
| *Settings ▸ Configure SQLNav…* | *SQLNav ▸ Settings…* (⌘,) |

`XDG_CONFIG_HOME` has no effect: to isolate the configuration, start the
executable with `CFFIXED_USER_HOME=/tmp/sqlnav-test HOME=/tmp/sqlnav-test`.

1. Copy the `.dmg` with AirDrop or download it with a browser (so that macOS
   quarantines it), drag SQLNav to *Applications*: on first launch macOS blocks
   it; follow the steps in [packaging.md](packaging.md). From then on a double click is enough.
2. Sharp icon in Finder, Dock and Launchpad; menus and windows in the language of
   the Mac.
3. *Edit* menu always enabled. ⌘C, ⌘V, ⌘X, ⌘Z, ⇧⌘Z and ⌘A, from the keyboard and from
   the menu, in a *Search* field and in the SQL editor; ⌘F in the editor. ⌘C in a
   grid copies the selected cells.
4. SQL editor: ⌘⌫ deletes to the beginning of the line, ⌥⌫ the word. In the tree ⌘⌫
   asks for confirmation before deleting the object.
5. ⌘W closes the tab. While a message is open *SQLNav ▸ Quit* is disabled and
   *Dock ▸ Quit* does not close the application.
6. Right-click the Dock icon: *New Connection* and *New Query*.
7. Finder: *Open With ▸ SQLNav* on an `.sql` file and on a test SQLite file.
8. Connection with *Save password*: the entry appears in the Keychain and the
   password is not asked for again on reopening.
9. Light and dark appearance from System Settings, with the application running.
10. macOS 15 or later: the first connection to a server on the local network asks
    for permission.

On a Mac without a development environment, use the kit built by
`packaging/macos/build-test-kit.sh`.

## 14. Server databases

Only on the test servers (Podman containers); MySQL and MariaDB need the `root`
user. The same commands are in the *File* menu.

1. Right-click an open connection: *New Connection* comes before *Edit
   Connection…* and *New Database…* before *New Query*. With a closed connection
   *New Database…* is disabled; with SQLite it does not appear.
2. *New Database…*: name `test_db`, character set `utf8mb4`; the collation list
   shows only those of the chosen set. With OK the database appears in the tree,
   selected. With a name already in use the dialog stays open and shows the
   server error.
3. Right-click the database ▸ *Edit Database…*: with MySQL and MariaDB you change
   the character set and the collation, with PostgreSQL the name and the owner. A
   query tab open on a renamed PostgreSQL database switches to the new name.
4. ⚠️ **Destructive, only on `test_db`:** *Delete Database…* asks for confirmation
   (the default button is *Cancel*), deletes the database and closes its data and
   design tabs.
5. *Edit* and *Delete* are disabled for `mysql`, `information_schema`,
   `performance_schema` and `sys`. With PostgreSQL the database set in the
   connection cannot be deleted: a message explains why.

## 15. Updates

Use a package with a version older than the one published on GitHub.

1. Startup: the main window can be used right away; after a few seconds *Software
   Update* appears, without blocking the rest or taking the focus.
2. *Download and Update*: bar, downloaded amount and animated indicator. *Stop* goes
   back to the offer; *Continue in Background* hides the window, which comes back at
   the end.
3. *Later*: you can keep working; the new version starts the next time SQLNav is
   opened (*Help ▸ About*; *SQLNav* menu on macOS).
4. *Restart Now* with a modified query: it asks whether to save; if you cancel, the
   application stays open.
5. Without a network: no message at startup; *Check for Updates…* shows the error.
6. With the latest version: *Check for Updates…* answers that SQLNav is up to date.

## 16. Importing and exporting connections

Use test connections and fake passwords: anyone can recover the passwords from a file
exported with them.

1. *File ▸ Export Connections…*: the dialog asks for the format, *SQLNav (.json)* or
   *Navicat (.ncx)*, and whether to include the saved passwords (off by default). Then
   you choose the file; if it already exists, you are asked to confirm.
2. *File ▸ Import Connections…*: the format is recognized from the content, even with
   a different extension. With any other kind of file an error appears and nothing is
   imported.
3. `.ncx` file exported by Navicat **with** passwords: the MySQL, MariaDB, PostgreSQL
   and SQLite connections appear in the tree, and the final message lists those left
   out (e.g. SQL Server). Opening a connection does not ask for the password.
4. `.ncx` file exported **without** passwords: the password is asked on opening.
5. `.ncx` file exported by SQLNav: import it into Navicat and check host, port, user,
   SSL, SSH tunnel and password.
6. `connections.json` has no passwords, even after importing.

Navicat 11 and earlier encode passwords differently: the connection is imported and a
notice asks you to enter the password again. The Navicat format has no groups,
environments, timeouts or database lists.

## 17. Console

1. *Tools ▸ Console* (Ctrl+Shift+T, ⌘⇧T on macOS): a terminal with the user's shell opens
   below the tabs, in the home folder. The same entry or the ✕ hides it; when it is
   opened again the shell is the same. `exit` closes the pane.
2. Drag the edge of the pane: `stty size` shows the new size. Try a full-screen program
   (`htop`, `vim`, `less`).
3. Ctrl+C stops the running command; Del and F5 go to the shell and do not act on the
   browser. Copy and paste: Ctrl+Shift+C/V, ⌘C/⌘V on macOS, context menu.
4. macOS: `@`, `#`, `[`, `]` and `~` typed with the ⌥ key and accented letters appear
   correctly; Homebrew programs are found.
5. Flatpak: `hostname` and `which psql` answer as in the system terminal. Without the
   `org.freedesktop.Flatpak` permission a notice says that the shell is inside the sandbox.
6. With a command running (`sleep 60`) close SQLNav: it asks for confirmation, with
   *Cancel* as the default (not in the Flatpak, where the command is stopped without
   asking).
