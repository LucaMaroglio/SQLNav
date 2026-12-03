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
- `sqlnav.svg` è l'icona dell'applicazione e viene installata come
  `it.lucamaroglio.sqlnav.svg` in `hicolor/scalable/apps`.

## Come vengono caricate
Le icone sono incorporate nell'eseguibile come risorse Qt (`:/sqlnav-icons/`)
e registrate come percorso di riserva di `QIcon::fromTheme`
(`src/ui/icons.cpp`): il tema ha sempre la precedenza.

## Verifica
```bash
build/debug/bin/sqlnav-icongallery
```
mostra tutte le icone a 16, 22, 32 e 48 px e nello stato disabilitato.
Con `--save file.png` salva l'immagine ed esce.

Anteprima attuale: `docs/screenshot/icone-temporanee.png`.
