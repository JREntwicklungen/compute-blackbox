# SPDX-License-Identifier: GPL-3.0-only
"""Compare wet-only PI32 renders across densities and measure the tails."""
import csv
import ctypes as ct
from pathlib import Path
import sys
import tempfile
import wave

import numpy as np

from nebelmaschine_profile import Entry, knobs, package


RATE, BLOCK = 48000, 64


def level(x):
    return float(10*np.log10(np.mean(x*x) + 1e-18))


def capture(entry, signal, density, feedback, freeze):
    entry.reset()
    # Slot 9 with the dry path muted. Keep division 4 stored and sync off.
    p = knobs(SYNC=4, DRY=0, DENSITY=density, FEEDBACK=feedback, **{"GRAIN SIZE": 758})
    p[24:32] = bytes(8)
    data = np.zeros((6*RATE, 2), dtype=np.int32)
    data[:4*RATE, :] = signal[:, None]
    for i in range(0, len(data), BLOCK):
        if i == 4*RATE and freeze:
            p[44+8] |= 8  # FREEZE, bit 67
        buf = (ct.c_int32 * (BLOCK*2)).from_buffer(data, 8*i)
        entry.call(p, buf, BLOCK)
    return data


def compare(work):
    with wave.open("web/audio/fluerescent-micro/kit.wav", "rb") as wav:
        assert wav.getparams()[:3] == (1, 2, RATE)
        signal = np.frombuffer(wav.readframes(4*RATE), dtype="<i2").astype(np.int32)*128
    old = Entry(Path("archive/llfx/nebelmaschine/nebelmaschine-v18.llfx"), work/"v18", 18)
    new = Entry(package, work/"v19", 19)
    assert old.metadata == new.metadata
    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow(["density", "feedback", "freeze_at_4s", "wet_dBFS", "peak_dBFS",
                     "corr_LR", "sd_50ms_dB", "tail_1_5_to_2s_dBFS"])
    for n in (24, 32, 36, 40, 46, 48):
        for fb, freeze in ((55, False), (55, True), (100, False)):
            y = capture(old, signal, n, fb, freeze)
            assert np.array_equal(y, capture(new, signal, n, fb, freeze)), (n, fb, freeze)
            y = y.astype(float)/(1 << 23)
            z = y[2*RATE:4*RATE]
            levels = [level(b) for b in z.reshape(40, -1, 2)]
            writer.writerow([n, fb, int(freeze), round(level(z), 3),
                             round(float(20*np.log10(np.max(np.abs(z)))), 3),
                             round(float(np.corrcoef(z.T)[0, 1]), 4), round(float(np.std(levels)), 3),
                             round(level(y[-RATE//2:]), 3)])


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        compare(Path(tmp))
