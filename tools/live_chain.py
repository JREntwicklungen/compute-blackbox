#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Legacy COMPUTE only. Default operation inspects a local archive."""
import argparse
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parent))
import device_recovery as d
from device_recovery import check, usb

APPS = {
    "25e87b520b2abcf7d4edc6b3f16b10d1aec6c21de3aaaef8478645ca6d15ed37": "0.9.7 da17ff1d7829",
    "ca1867377a1c1e61e61d5a70ea8e6d09ea7b7ab97b5794f4a008b5f5d0eda350": "0.9.9-alpha.usb.2",
}
STAGE = "1531b52db5459fb1617b8e5c9ec0eb2fd49a193d1059da7801526a322a905408"
BASE, RECORD, END = 0xe4000, 0xe4f00, 0xe5000


class MarkerOnly:
    def holds(self, address, length):
        return address == BASE and length == 4096


def plan(raw, chip):
    check(chip == 0xeb6014 and len(raw) == d.SIZE, "Unsupported NOR")
    d.boot_profile(raw)
    app = APPS.get(d.digest(raw[d.HEAD:0x54000]).hex())
    check(app, "Unknown firmware")
    check(d.active_update(raw) == RECORD, "No unique pending update at E4F00")
    check(raw[BASE:RECORD] == b'\xff' * (RECORD-BASE), "Occupied marker sector")
    check(d.digest(raw[0xe0000:END]).hex() == STAGE, "Unknown loader or transaction")
    target = raw[:BASE] + b'\xff' * 4096 + raw[END:]
    check(d.active_update(target) is None, "Pending record remains")
    return app, target


def repair(dev, chip, saved, target):
    live = d.capture(dev, chip)
    check(live == saved and plan(live, chip.flash_id)[1] == target, "Snapshot mismatch")
    dev.window = MarkerOnly()
    try:
        dev.erase_sector(BASE)
    finally:
        dev.window = None
    check(d.capture(dev, chip) == target, "Verification failed. Keep connected.")
    print("Verified twice. Restart requested.")
    dev.run_app()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("--clear-marker", metavar="NOR_SHA256")
    parser.add_argument("--loader", type=Path, default=Path("build/preset-rescue/wl82loader.bin"))
    args = parser.parse_args()
    saved, jedec = d.unpack(args.archive.read_bytes())
    app, target = plan(saved, jedec)
    sha = d.digest(saved).hex()
    print(f"{app} · sector E4000 · NOR SHA-256 {sha}")
    if args.clear_marker is None:
        return
    check(args.clear_marker == sha, "Expected hash from the inspected backup")
    loader = args.loader.read_bytes()
    check(len(loader) == usb.LOADER_SIZE and d.digest(loader).hex() == usb.LOADER_SHA256,
          "Wrong RAM loader")
    if input("Erase E4000 and restart? Type ERASE E4000 to confirm: ") != "ERASE E4000":
        sys.exit("Cancelled")
    msc = usb.wait_for_pedal(usb.Libusb(), print)
    try:
        dev = usb.Uboot(msc)
        chip = usb.attach(dev, loader, print)
        repair(dev, chip, saved, target)
    finally:
        msc.close()


if __name__ == "__main__":
    main()
