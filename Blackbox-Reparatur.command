#!/bin/zsh
# SPDX-License-Identifier: GPL-3.0-only
set -eu
cd "${0:A:h}"
umask 077
python=$(command -v python3)
command -v node >/dev/null
loader=build/preset-rescue/wl82loader.bin
"$python" -E -s -B tools/device_recovery.py check --loader "$loader"
mkdir -p "$HOME/Documents/BlackBox-Sicherung"
folder=$(mktemp -d "$HOME/Documents/BlackBox-Sicherung/LiveChain-XXXXXXXX")
echo "Sicherung unter $folder"
echo 'Nur nach beendetem Update bei Live Chain und leerer Library. Audio stoppen.'
echo 'Nach „waiting for the pedal“ im Installer Enter USB ROM recovery wählen.'
sudo "$python" -E -s -B -u tools/device_recovery.py backup --loader "$loader" --folder "$folder"
files=("$folder"/*.compute-device(N))
(( ${#files} == 1 )) || exit 1
archive=$files[1]
"$python" -I -B tools/live_chain.py "$archive"
sha=$(node --input-type=module - "$archive" <<'JS'
import fs from 'node:fs';
import {createHash} from 'node:crypto';
import {readLibrary} from './web/lib6.js';
const raw=new Uint8Array(fs.readFileSync(process.argv[2]).subarray(12,-32));
const lib=readLibrary(raw,"LIB6");
console.error(lib.files.size,"Dateien,",lib.banks.map(b=>b.positions.filter(Boolean).length),"Presets je Bank");
if(!lib.files.size || !lib.banks.some(b=>b.positions.some(Boolean))) throw Error("Leere Bibliothek");
console.log(createHash("sha256").update(raw).digest("hex"));
JS
)
echo 'Prüfung abgeschlossen. Nur bei erneut gestarteter COMPUTE-Box fortfahren.'
echo 'Bei Stromausfall kann eine weitere Wiederherstellung nötig sein. USB angeschlossen lassen.'
echo 'Enter für Ende ohne Änderung. Für die Reparatur JA eingeben.'
read -r answer
[[ "$answer" == JA ]] || exit 0
echo 'Nach der Bestätigung auf „waiting for the pedal“ warten. Wieder verbinden und erneut Enter USB ROM recovery wählen.'
sudo "$python" -I -B -u tools/live_chain.py "$archive" --loader "$loader" --clear-marker "$sha"
