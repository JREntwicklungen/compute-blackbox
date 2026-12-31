#!/bin/sh
set -eu
d=$(mktemp -d)
trap 'rm -f "$d/ep4" "$d/ep4.pcm" "$d/marked.pcm" "$d/usb_coeff.inc" "$d/di" "$d/test.pcm"; rmdir "$d"' EXIT
python3 tools/usb_filter.py > "$d/usb_coeff.inc"
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all -DCOMPUTE_WET=1 -I"$d" tests/di_latency.c firmware/usb/asrc.c -o "$d/di"
"$d/di" > "$d/test.pcm"
python3 tests/di_probe.py "$d/test.pcm"

# Reference stereo PCM captured with the 64eec96f service order. Check
# packet content independently of the earlier send and diagnostic tags.
for image in ep4 marked; do
    flags=
    if [ "$image" = marked ]; then flags=-DCOMPUTE_DI_PROBE=1; fi
    "${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-function -fsanitize=undefined -fno-sanitize-recover=all -DCOMPUTE_WET=1 $flags -I"$d" tests/di_ep4.c firmware/usb/asrc.c -o "$d/ep4"
    "$d/ep4" > "$d/$image.pcm"
done
python3 - "$d" <<'PYTEST'
from pathlib import Path
import hashlib,sys
d=Path(sys.argv[1])
raw=(d/'ep4.pcm').read_bytes()
probe=(d/'marked.pcm').read_bytes()
assert hashlib.sha256(raw).hexdigest()=='aa64776e72f8d3245f79cb7080d861a8a6ea32cda5145e1eb566b457db095cf8'
assert raw!=probe and raw[::4]==probe[::4] and raw[1::4]==probe[1::4]
print('PASS EP4 early submission, reference stereo PCM and unchanged probe left')
PYTEST
