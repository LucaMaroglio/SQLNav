-- SQLNav — database di esempio SQLite (creato da dev/testdb.sh sqlite).
-- Copre: INTEGER PRIMARY KEY (alias di rowid), PK composte, FK, UNIQUE, CHECK,
-- indici, BLOB, NULL, tabella senza PK, tabella WITHOUT ROWID, vista, trigger.

PRAGMA foreign_keys = ON;
BEGIN;

CREATE TABLE categorie (
    id          INTEGER PRIMARY KEY,
    nome        TEXT NOT NULL UNIQUE,
    descrizione TEXT
);

CREATE TABLE prodotti (
    id           INTEGER PRIMARY KEY AUTOINCREMENT,
    categoria_id INTEGER NOT NULL REFERENCES categorie (id) ON UPDATE CASCADE ON DELETE RESTRICT,
    codice       TEXT    NOT NULL UNIQUE,
    nome         TEXT    NOT NULL,
    prezzo       NUMERIC NOT NULL DEFAULT 0,
    disponibile  INTEGER NOT NULL DEFAULT 1,
    peso_kg      REAL,
    attributi    TEXT,   -- JSON
    immagine     BLOB,
    creato_il    TEXT    NOT NULL DEFAULT CURRENT_TIMESTAMP
);
CREATE INDEX ix_prodotti_categoria ON prodotti (categoria_id);

CREATE TABLE clienti (
    id                 INTEGER PRIMARY KEY,
    ragione_sociale    TEXT NOT NULL,
    email              TEXT NOT NULL UNIQUE,
    telefono           TEXT,
    citta              TEXT NOT NULL,
    tipo               TEXT NOT NULL DEFAULT 'privato' CHECK (tipo IN ('privato', 'azienda')),
    note               TEXT,
    data_registrazione TEXT NOT NULL,
    attivo             INTEGER NOT NULL DEFAULT 1
);
CREATE INDEX ix_clienti_citta ON clienti (citta);

CREATE TABLE ordini (
    id          INTEGER PRIMARY KEY,
    cliente_id  INTEGER NOT NULL REFERENCES clienti (id) ON UPDATE CASCADE ON DELETE RESTRICT,
    data_ordine TEXT    NOT NULL,
    stato       TEXT    NOT NULL DEFAULT 'nuovo' CHECK (stato IN ('nuovo','spedito','consegnato','annullato')),
    totale      NUMERIC NOT NULL DEFAULT 0
);
CREATE INDEX ix_ordini_data ON ordini (data_ordine);

CREATE TABLE righe_ordine (
    ordine_id       INTEGER NOT NULL REFERENCES ordini (id) ON DELETE CASCADE,
    riga            INTEGER NOT NULL,
    prodotto_id     INTEGER NOT NULL REFERENCES prodotti (id) ON DELETE RESTRICT,
    quantita        INTEGER NOT NULL CHECK (quantita > 0),
    prezzo_unitario NUMERIC NOT NULL,
    PRIMARY KEY (ordine_id, riga)
) WITHOUT ROWID;
CREATE INDEX ix_righe_prodotto ON righe_ordine (prodotto_id);

-- Tabella volutamente SENZA chiave primaria (si modifica tramite rowid).
CREATE TABLE registro_eventi (
    momento   TEXT NOT NULL,
    livello   TEXT NOT NULL,
    messaggio TEXT
);

INSERT INTO categorie (nome, descrizione) VALUES
    ('Hardware',   'Componenti e periferiche'),
    ('Software',   'Licenze e abbonamenti'),
    ('Rete',       'Apparati di rete'),
    ('Accessori',  NULL),
    ('Formazione', 'Corsi e materiale didattico');

WITH RECURSIVE seq(n) AS (SELECT 1 UNION ALL SELECT n + 1 FROM seq WHERE n < 120)
INSERT INTO prodotti (categoria_id, codice, nome, prezzo, disponibile, peso_kg, attributi, immagine)
SELECT
    (n % 5) + 1,
    'P' || substr('0000000' || n, -7),
    'Prodotto ' || n,
    round(5 + (n * 37 % 2000) + (n % 100) / 100.0, 2),
    CASE WHEN n % 7 = 0 THEN 0 ELSE 1 END,
    CASE WHEN n % 4 = 0 THEN NULL ELSE round((n % 50) / 3.0, 2) END,
    CASE WHEN n % 3 = 0 THEN NULL
         ELSE json_object('colore', CASE n % 4 WHEN 0 THEN 'nero' WHEN 1 THEN 'bianco' WHEN 2 THEN 'rosso' ELSE 'blu' END,
                          'garanzia_mesi', 12 * ((n % 3) + 1)) END,
    CASE WHEN n % 10 = 0 THEN X'89504E470D0A1A0A' ELSE NULL END
FROM seq;

WITH RECURSIVE seq(n) AS (SELECT 1 UNION ALL SELECT n + 1 FROM seq WHERE n < 500)
INSERT INTO clienti (ragione_sociale, email, telefono, citta, tipo, note, data_registrazione, attivo)
SELECT
    CASE WHEN n % 3 = 0 THEN 'Azienda ' || n || ' S.r.l.' ELSE 'Cliente ' || n END,
    'cliente' || n || '@example.test',
    CASE WHEN n % 5 = 0 THEN NULL ELSE '+39 0' || (100000000 + n * 7919) END,
    CASE n % 8 WHEN 0 THEN 'Milano' WHEN 1 THEN 'Roma' WHEN 2 THEN 'Torino' WHEN 3 THEN 'Napoli'
               WHEN 4 THEN 'Bologna' WHEN 5 THEN 'Firenze' WHEN 6 THEN 'Bari' ELSE 'Palermo' END,
    CASE WHEN n % 3 = 0 THEN 'azienda' ELSE 'privato' END,
    CASE WHEN n % 11 = 0 THEN 'Cliente con note: àèìòù €' ELSE NULL END,
    date('2020-01-01', '+' || (n * 3) || ' days'),
    CASE WHEN n % 13 = 0 THEN 0 ELSE 1 END
FROM seq;

WITH RECURSIVE seq(n) AS (SELECT 1 UNION ALL SELECT n + 1 FROM seq WHERE n < 2000)
INSERT INTO ordini (cliente_id, data_ordine, stato)
SELECT
    (n * 7 % 500) + 1,
    datetime('2023-01-01 08:00:00', '+' || (n * 317) || ' minutes'),
    CASE n % 4 WHEN 0 THEN 'nuovo' WHEN 1 THEN 'spedito' WHEN 2 THEN 'consegnato' ELSE 'annullato' END
FROM seq;

WITH RECURSIVE r(n) AS (SELECT 1 UNION ALL SELECT n + 1 FROM r WHERE n < 4)
INSERT INTO righe_ordine (ordine_id, riga, prodotto_id, quantita, prezzo_unitario)
SELECT o.id, r.n, ((o.id * 13 + r.n * 29) % 120) + 1, ((o.id + r.n) % 5) + 1, p.prezzo
FROM ordini o
JOIN r ON r.n <= (o.id % 4) + 1
JOIN prodotti p ON p.id = ((o.id * 13 + r.n * 29) % 120) + 1;

UPDATE ordini SET totale = (
    SELECT round(sum(quantita * prezzo_unitario), 2) FROM righe_ordine WHERE ordine_id = ordini.id
);

INSERT INTO registro_eventi VALUES
    ('2024-05-01 10:00:00', 'INFO',  'Avvio'),
    ('2024-05-01 10:00:00', 'INFO',  'Avvio'),
    ('2024-05-01 10:05:00', 'WARN',  NULL),
    ('2024-05-01 10:07:00', 'ERROR', 'Connessione persa');

CREATE VIEW v_ordini_clienti AS
SELECT o.id AS ordine_id, o.data_ordine, o.stato, o.totale,
       c.id AS cliente_id, c.ragione_sociale, c.citta
FROM ordini o JOIN clienti c ON c.id = o.cliente_id;

CREATE TRIGGER trg_righe_ordine_ai AFTER INSERT ON righe_ordine
BEGIN
    UPDATE ordini SET totale = totale + NEW.quantita * NEW.prezzo_unitario
    WHERE id = NEW.ordine_id;
END;

COMMIT;
