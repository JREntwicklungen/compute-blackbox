#!/bin/sh
set -eu
d=$(mktemp -d)
trap 'rm -f "$d/usb_coeff.inc" "$d/di" "$d/test.pcm"; rmdir "$d"' EXIT
python3 tools/usb_filter.py > "$d/usb_coeff.inc"
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all -DCOMPUTE_WET=1 -I"$d" tests/di_latency.c firmware/usb/asrc.c -o "$d/di"
"$d/di" > "$d/test.pcm"
python3 tests/di_probe.py "$d/test.pcm"
