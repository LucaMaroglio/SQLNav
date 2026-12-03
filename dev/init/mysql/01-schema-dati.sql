-- SQLNav — database di esempio per MariaDB 11.x e MySQL 8.x.
-- Eseguito automaticamente al primo avvio del container (docker-entrypoint-initdb.d).
-- Copre: PK semplici e composte, FK, UNIQUE, indici, ENUM, JSON, BLOB, DECIMAL,
-- date/ore, NULL, tabella senza PK, vista, trigger, funzione e procedura.

USE sqlnav_test;
SET NAMES utf8mb4;

CREATE TABLE categorie (
    id          INT UNSIGNED NOT NULL AUTO_INCREMENT,
    nome        VARCHAR(50)  NOT NULL,
    descrizione TEXT         NULL,
    PRIMARY KEY (id),
    UNIQUE KEY uq_categorie_nome (nome)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COMMENT='Categorie di prodotto';

CREATE TABLE prodotti (
    id           INT UNSIGNED  NOT NULL AUTO_INCREMENT,
    categoria_id INT UNSIGNED  NOT NULL,
    codice       CHAR(8)       NOT NULL,
    nome         VARCHAR(100)  NOT NULL,
    prezzo       DECIMAL(10,2) NOT NULL DEFAULT 0.00,
    disponibile  TINYINT(1)    NOT NULL DEFAULT 1,
    peso_kg      FLOAT         NULL,
    attributi    JSON          NULL,
    immagine     BLOB          NULL,
    creato_il    TIMESTAMP     NOT NULL DEFAULT CURRENT_TIMESTAMP,
    PRIMARY KEY (id),
    UNIQUE KEY uq_prodotti_codice (codice),
    KEY ix_prodotti_categoria (categoria_id),
    CONSTRAINT fk_prodotti_categoria FOREIGN KEY (categoria_id) REFERENCES categorie (id)
        ON UPDATE CASCADE ON DELETE RESTRICT
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

CREATE TABLE clienti (
    id                 INT UNSIGNED NOT NULL AUTO_INCREMENT,
    ragione_sociale    VARCHAR(100) NOT NULL,
    email              VARCHAR(120) NOT NULL,
    telefono           VARCHAR(20)  NULL,
    citta              VARCHAR(50)  NOT NULL,
    tipo               ENUM('privato','azienda') NOT NULL DEFAULT 'privato',
    note               TEXT         NULL,
    data_registrazione DATE         NOT NULL,
    attivo             TINYINT(1)   NOT NULL DEFAULT 1,
    PRIMARY KEY (id),
    UNIQUE KEY uq_clienti_email (email),
    KEY ix_clienti_citta (citta)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

CREATE TABLE ordini (
    id          INT UNSIGNED  NOT NULL AUTO_INCREMENT,
    cliente_id  INT UNSIGNED  NOT NULL,
    data_ordine DATETIME      NOT NULL,
    stato       ENUM('nuovo','spedito','consegnato','annullato') NOT NULL DEFAULT 'nuovo',
    totale      DECIMAL(12,2) NOT NULL DEFAULT 0.00,
    PRIMARY KEY (id),
    KEY ix_ordini_data (data_ordine),
    KEY ix_ordini_cliente_stato (cliente_id, stato),
    CONSTRAINT fk_ordini_cliente FOREIGN KEY (cliente_id) REFERENCES clienti (id)
        ON UPDATE CASCADE ON DELETE RESTRICT
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

CREATE TABLE righe_ordine (
    ordine_id       INT UNSIGNED      NOT NULL,
    riga            SMALLINT UNSIGNED NOT NULL,
    prodotto_id     INT UNSIGNED      NOT NULL,
    quantita        INT               NOT NULL,
    prezzo_unitario DECIMAL(10,2)     NOT NULL,
    PRIMARY KEY (ordine_id, riga),
    KEY ix_righe_prodotto (prodotto_id),
    CONSTRAINT fk_righe_ordine   FOREIGN KEY (ordine_id)   REFERENCES ordini (id)   ON DELETE CASCADE,
    CONSTRAINT fk_righe_prodotto FOREIGN KEY (prodotto_id) REFERENCES prodotti (id) ON DELETE RESTRICT,
    CONSTRAINT ck_righe_quantita CHECK (quantita > 0)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

-- Tabella volutamente SENZA chiave primaria (per provare la modifica dati senza PK).
CREATE TABLE registro_eventi (
    momento  DATETIME     NOT NULL,
    livello  VARCHAR(10)  NOT NULL,
    messaggio VARCHAR(255) NULL
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

-- ---------------------------------------------------------------------------
-- Dati: sequenza 1..10000 con un prodotto cartesiano di cifre. Tabelle normali,
-- non TEMPORARY: MySQL non consente di riaprire una tabella temporanea nella
-- stessa query (ERROR 1137). Compatibile
-- con MariaDB e MySQL senza CTE ricorsive).
-- ---------------------------------------------------------------------------
CREATE TABLE cifre (d TINYINT UNSIGNED NOT NULL);
INSERT INTO cifre VALUES (0),(1),(2),(3),(4),(5),(6),(7),(8),(9);
CREATE TABLE seq (n INT UNSIGNED NOT NULL PRIMARY KEY);
INSERT INTO seq (n)
SELECT a.d + b.d * 10 + c.d * 100 + e.d * 1000 + 1
FROM cifre a CROSS JOIN cifre b CROSS JOIN cifre c CROSS JOIN cifre e;

INSERT INTO categorie (nome, descrizione) VALUES
    ('Hardware',   'Componenti e periferiche'),
    ('Software',   'Licenze e abbonamenti'),
    ('Rete',       'Apparati di rete'),
    ('Accessori',  NULL),
    ('Formazione', 'Corsi e materiale didattico');

INSERT INTO prodotti (categoria_id, codice, nome, prezzo, disponibile, peso_kg, attributi, immagine)
SELECT
    (n % 5) + 1,
    CONCAT('P', LPAD(n, 7, '0')),
    CONCAT('Prodotto ', n),
    ROUND(5 + (n * 37 % 2000) + (n % 100) / 100, 2),
    IF(n % 7 = 0, 0, 1),
    IF(n % 4 = 0, NULL, ROUND((n % 50) / 3, 2)),
    IF(n % 3 = 0, NULL, JSON_OBJECT('colore', ELT((n % 4) + 1, 'nero', 'bianco', 'rosso', 'blu'), 'garanzia_mesi', 12 * ((n % 3) + 1))),
    IF(n % 10 = 0, UNHEX('89504E470D0A1A0A'), NULL)
FROM seq WHERE n <= 120;

INSERT INTO clienti (ragione_sociale, email, telefono, citta, tipo, note, data_registrazione, attivo)
SELECT
    IF(n % 3 = 0, CONCAT('Azienda ', n, ' S.r.l.'), CONCAT('Cliente ', n)),
    CONCAT('cliente', n, '@example.test'),
    IF(n % 5 = 0, NULL, CONCAT('+39 0', 100000000 + n * 7919)),
    ELT((n % 8) + 1, 'Milano', 'Roma', 'Torino', 'Napoli', 'Bologna', 'Firenze', 'Bari', 'Palermo'),
    IF(n % 3 = 0, 'azienda', 'privato'),
    IF(n % 11 = 0, 'Cliente con note: àèìòù €', NULL),
    DATE_ADD('2020-01-01', INTERVAL (n * 3) DAY),
    IF(n % 13 = 0, 0, 1)
FROM seq WHERE n <= 500;

INSERT INTO ordini (cliente_id, data_ordine, stato)
SELECT
    (n * 7 % 500) + 1,
    DATE_ADD('2023-01-01 08:00:00', INTERVAL (n * 317) MINUTE),
    ELT((n % 4) + 1, 'nuovo', 'spedito', 'consegnato', 'annullato')
FROM seq WHERE n <= 2000;

INSERT INTO righe_ordine (ordine_id, riga, prodotto_id, quantita, prezzo_unitario)
SELECT o.id, r.n, ((o.id * 13 + r.n * 29) % 120) + 1, ((o.id + r.n) % 5) + 1, p.prezzo
FROM ordini o
JOIN seq r ON r.n <= (o.id % 4) + 1
JOIN prodotti p ON p.id = ((o.id * 13 + r.n * 29) % 120) + 1;

UPDATE ordini o
JOIN (SELECT ordine_id, SUM(quantita * prezzo_unitario) AS tot FROM righe_ordine GROUP BY ordine_id) t
  ON t.ordine_id = o.id
SET o.totale = t.tot;

INSERT INTO registro_eventi VALUES
    ('2024-05-01 10:00:00', 'INFO',  'Avvio'),
    ('2024-05-01 10:00:00', 'INFO',  'Avvio'),          -- riga duplicata, voluta
    ('2024-05-01 10:05:00', 'WARN',  NULL),
    ('2024-05-01 10:07:00', 'ERROR', 'Connessione persa');

DROP TABLE seq;
DROP TABLE cifre;

-- ---------------------------------------------------------------------------
-- Vista, trigger, funzione, procedura
-- ---------------------------------------------------------------------------
CREATE VIEW v_ordini_clienti AS
SELECT o.id AS ordine_id, o.data_ordine, o.stato, o.totale,
       c.id AS cliente_id, c.ragione_sociale, c.citta
FROM ordini o JOIN clienti c ON c.id = o.cliente_id;

DELIMITER //

CREATE TRIGGER trg_righe_ordine_ai AFTER INSERT ON righe_ordine
FOR EACH ROW
BEGIN
    UPDATE ordini SET totale = totale + NEW.quantita * NEW.prezzo_unitario
    WHERE id = NEW.ordine_id;
END//

CREATE FUNCTION f_totale_cliente(p_cliente INT UNSIGNED) RETURNS DECIMAL(14,2)
    READS SQL DATA
BEGIN
    DECLARE v DECIMAL(14,2);
    SELECT COALESCE(SUM(totale), 0) INTO v FROM ordini
    WHERE cliente_id = p_cliente AND stato <> 'annullato';
    RETURN v;
END//

CREATE PROCEDURE p_ordini_per_stato(IN p_stato VARCHAR(20))
    READS SQL DATA
BEGIN
    SELECT id, cliente_id, data_ordine, totale FROM ordini
    WHERE stato = p_stato ORDER BY data_ordine DESC LIMIT 50;
END//

DELIMITER ;
