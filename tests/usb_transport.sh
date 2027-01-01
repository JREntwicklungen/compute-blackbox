#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
set -eu
mkdir -p build/host
python3 tools/usb_filter.py > build/host/usb_coeff.inc
for test in usb_drift usb_transport; do
    clang -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
        -DCOMPUTE_WET=1 -Ibuild/host -Ifirmware/usb \
        "tests/$test.c" firmware/usb/asrc.c -o "build/host/$test"
    "build/host/$test"
done
