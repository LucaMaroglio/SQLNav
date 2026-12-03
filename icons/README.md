# Icone di SQLNav

Le icone in `sqlnav/` sono **temporanee**: segnaposto geometrici generati da
`genera-icone-temporanee.py`. Le definitive le disegnerà Luca a fine sviluppo.

## Regole
- Dove esiste un'icona adatta nel tema Breeze si usa quella; qui ci sono solo
  le icone specifiche del dominio.
- Formato SVG, area 24×24, nome `sqlnav-<nome>.svg`. Per sostituire un'icona
  basta sovrascrivere il file con lo stesso nome: il codice non cambia.
- Lo stato "connessione chiusa" non ha icone proprie: si usa lo stato
  disabilitato (grigio) dell'icona del motore.
- `icon.svg` (con la versione raster `icon.png`) è l'icona dell'applicazione e
  viene installata come `it.lucamaroglio.sqlnav.svg` in `hicolor/scalable/apps`;
  `logo.png` (icona e scritta) è il logo delle schermate informative. Sono le
  definitive, disegnate da Luca; la vecchia `sqlnav/sqlnav.svg` è stata tolta.

## Modalità scura
Le icone in `sqlnav/` si disegnano con un motore proprio (`src/ui/icons.cpp`)
che, con la palette scura, sostituisce alcuni colori:

| Chiaro | Scuro | Uso |
|---|---|---|
| contorno `#4d5656` | `#cfd4d6` | contorni |
| `#7f8c8d` | `#a1a9b1` | grigi secondari |
| riempimento `#fcfcfc` | `#31363b` | corpi di fogli e tabelle (non nei `<text>`) |
| `#9b59b6`, `#2980b9`, `#336791`, `#16a085`, `#a0522d` | più chiari | accenti cupi |

Il riempimento `#4d5656` (schermi, terminali) e i testi bianchi restano come
sono. Disegnando icone nuove conviene usare questi colori, così la variante
scura viene da sé. Per il logo, la parte "SQL" della scritta (blu notte)
diventa chiara.

## Come vengono caricate
Le icone sono incorporate nell'eseguibile come risorse Qt (`:/sqlnav-icons/`)
e registrate come percorso di riserva di `QIcon::fromTheme`
(`src/ui/icons.cpp`): il tema ha sempre la precedenza.

## Verifica
```bash
build/debug/bin/sqlnav-icongallery
```
mostra tutte le icone a 16, 22, 32 e 48 px e nello stato disabilitato.
Con `--save file.png` salva l'immagine ed esce, con `--dark` usa la palette
Breeze Scuro.

Anteprime attuali: `docs/screenshot/icone-temporanee.png` e
`docs/screenshot/icone-temporanee-scuro.png`.
