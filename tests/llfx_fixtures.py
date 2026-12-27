# SPDX-License-Identifier: GPL-3.0-only
"""Paths for regression scenarios that use retired LLFX alongside current ones."""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PUBLISHED = ROOT / "web/modules/pedal-effects-v1"
ARCHIVE = ROOT / "archive/llfx/legacy/pedal-effects-v1"


def pedal_fixture(name):
    file = name + ".llfx"
    archived = ARCHIVE / file
    return archived if archived.is_file() else PUBLISHED / file
