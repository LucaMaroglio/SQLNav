# Contribuire a SQLNav

*[Read in English](../../CONTRIBUTING.md)*

Issue e pull request si possono scrivere in italiano o in inglese.

## Segnalare problemi

- **Errori e idee:** aprire una [issue](https://github.com/LucaMaroglio/SQLNav/issues/new/choose).
- **Problemi di sicurezza:** segnalarli in privato, come spiegato in
  [SECURITY.md](../../SECURITY.md#sicurezza).

Togliere da log, schermate e SQL password, indirizzi dei server e dati reali.

## Modificare il codice

Prima di una modifica estesa aprire una issue, per concordare l'approccio. Il
[README](../../README.it.md) elenca ciò che è escluso dal progetto. Poi:

1. creare un branch da `main`;
2. aggiungere o aggiornare i test (Qt Test) per ciò che si modifica;
3. eseguire `scripts/build.sh`, che compila con AddressSanitizer e
   UndefinedBehaviorSanitizer ed esegue i test;
4. se la modifica riguarda un server di database, eseguire anche
   `scripts/build.sh --db-tests`;
5. aprire una pull request che spieghi il motivo della modifica e indichi su quale
   sistema è stata provata.

Requisiti e opzioni sono nel [README](../../README.it.md). Usare solo i **container
di prova** o file SQLite, mai server reali.

## Convenzioni

- C++20 con Qt 6 Widgets e KDE Frameworks 6. I database si raggiungono con
  `libmariadb`, `libpq` e `sqlite3`: QtSql non si usa.
- Le differenze fra Linux e macOS stanno in `src/platform/linux` e
  `src/platform/mac`. Una modifica al codice comune deve funzionare su entrambi.
- I testi dell'interfaccia sono in inglese, dentro `i18n()`; la traduzione italiana è
  in `po/it/sqlnav.po`: vedi [localizzazione.md](localizzazione.md).
- Le password restano nel portachiavi del sistema, mai nei profili o nei log.
- Non usare icone, loghi o grafica di altri programmi.
- Commenti e messaggi di commit del progetto sono in italiano; nei contributi va
  bene anche l'inglese.
- I documenti per gli utenti esistono in inglese e in italiano: aggiornarli entrambi,
  oppure indicare nella pull request che serve una traduzione.

## Licenza

I contributi sono distribuiti con licenza [GNU GPL 3.0](../../LICENSE)
(`GPL-3.0-only`), come il resto del progetto. Ogni file sorgente inizia con
l'intestazione SPDX.
