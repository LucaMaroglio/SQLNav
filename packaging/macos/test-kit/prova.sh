#!/bin/bash
# SPDX-FileCopyrightText: 2026 Luca Maroglio
# SPDX-License-Identifier: GPL-3.0-only
#
# SQLNav — prove automatiche su questo Mac. Uso: bash prova.sh
#
# Non installa nulla e non usa rete né password. Scrive solo nella cartella del
# kit (risultati-…) e in una home temporanea, eliminata alla fine.

cd "$(dirname "${BASH_SOURCE[0]}")" || exit 1
KIT=$(pwd)
BIN=$KIT/Prove.app/Contents/MacOS
if xattr -p com.apple.quarantine "$BIN/carica" >/dev/null 2>&1; then
    echo "macOS ha messo in quarantena il kit perché è arrivato da un altro computer."
    echo "Per toglierla SOLO alla copia usata dai test (il DMG resta com'è):"
    echo
    echo "    xattr -dr com.apple.quarantine \"$KIT/Prove.app\""
    exit 1
fi

OUT=$KIT/risultati-$(sw_vers -productVersion)-$(date +%Y%m%d-%H%M%S)
TMPHOME=$(mktemp -d)
trap 'rm -rf -- "$TMPHOME"' EXIT
mkdir -p "$OUT/schermate" "$OUT/test"
LOG=$OUT/resoconto.txt
say() { echo "$*" | tee -a "$LOG"; }
export HOME=$TMPHOME CFFIXED_USER_HOME=$TMPHOME
unset SQLNAV_TEST_DB
errors=0

# Esegue un comando con un limite di tempo in secondi.
limited() { perl -e '$t = shift; $p = fork; if (!$p) { exec @ARGV; exit 127 } $SIG{ALRM} = sub { kill 9, $p; waitpid $p, 0; exit 124 }; alarm $t; waitpid $p, 0; exit($? & 127 ? 128 + ($? & 127) : $? >> 8)' "$@"; }

say "SQLNav: prove del $(date '+%d/%m/%Y %H:%M')"
say "macOS $(sw_vers -productVersion) ($(sw_vers -buildVersion)), $(sysctl -n hw.model), $(sysctl -n machdep.cpu.brand_string)"
[[ $(sysctl -in sysctl.proc_translated) == 1 ]] && say "Nota: shell eseguita tramite Rosetta."

say ""
say "1. Librerie: caricamento con tutti i simboli"
count=0; bad=0
while IFS= read -r f; do
    file -b "$f" | grep -q '^Mach-O' || continue
    count=$((count + 1))
    if ! message=$(limited 120 "$BIN/carica" "$f" 2>&1); then
        bad=$((bad + 1)); say "   ERRORE ${f#"$KIT/"}"; say "$message"
    fi
done < <(find "$KIT/Prove.app/Contents/Frameworks" "$KIT/Prove.app/Contents/PlugIns" -type f)
say "   $count file, $bad errori"
errors=$((errors + bad))

say ""
say "2. Test automatici (SQLite e interfaccia; i server di prova non servono)"
for t in "$BIN"/*test; do
    name=$(basename "$t")
    # I test confrontano i messaggi in inglese; le schermate usano la lingua del Mac.
    LANGUAGE=en QT_QPA_PLATFORM=offscreen limited 300 "$t" > "$OUT/test/$name.txt" 2>&1
    code=$?
    say "$(printf '   %-26s %s' "$name" "$(grep '^Totals' "$OUT/test/$name.txt" || echo 'nessun riepilogo')")"
    if [[ $code != 0 ]]; then
        errors=$((errors + 1)); say "   ERRORE: codice di uscita $code"
        grep -A3 '^FAIL!' "$OUT/test/$name.txt" | tee -a "$LOG"
    fi
done

say ""
say "3. Schermate dell'interfaccia (si aprono e chiudono finestre: non toccare nulla)"
say "   I messaggi \"impossibile connettersi\" sono normali: qui i server di prova non ci sono."
for mode in chiaro scuro; do
    options=(); [[ $mode == scuro ]] && options=(--dark)
    mkdir -p "$OUT/schermate/$mode"
    limited 600 "$BIN/sqlnav-snapshots" "$OUT/schermate/$mode" ${options[@]+"${options[@]}"} > "$OUT/schermate-$mode.txt" 2>&1
    code=$?
    say "   tema $mode: $(find "$OUT/schermate/$mode" -name '*.png' | wc -l | tr -d ' ') immagini, codice di uscita $code"
    [[ $code == 0 ]] || errors=$((errors + 1))
done

say ""
if [[ $errors == 0 ]]; then say "ESITO: tutto superato"; else say "ESITO: $errors problemi"; fi
ditto -c -k --keepParent "$OUT" "$OUT.zip"
echo "Da riportare sul Mac mini: $OUT.zip"
[[ $errors == 0 ]]
