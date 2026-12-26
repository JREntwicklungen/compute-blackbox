# SPDX-License-Identifier: GPL-3.0-only
"""Produce a local two-profile FWSC bundle without altering published assets."""

from pathlib import Path
import hashlib
import json
import subprocess
import sys
import zipfile

build = Path(sys.argv[1])
target = Path(sys.argv[2])
files = {}
manifest = {}
packages = []
for name, profile, loader in [
    ("m12-unified", "Legacy", "UFS7"),
    ("m12-modern", "Modern", "UFS8"),
]:
    folder = build / name
    subprocess.run([sys.executable, "tests/package.py", folder], check=True)
    metadata = json.loads((folder / "manifest.json").read_bytes())
    (entry,) = metadata.pop("packages")
    assert not manifest or manifest == metadata
    manifest = metadata
    assert metadata["llfxAbi"] == "1.4" and metadata["version"] == "0.8.7-switching"
    assert (
        entry["layout"] == "LIB6"
        and entry["loader"] == loader
        and entry["profile"] == profile
    )
    data = (folder / entry["file"]).read_bytes()
    assert (
        len(data) == entry["size"]
        and hashlib.sha256(data).hexdigest() == entry["sha256"]
    )
    packages.append(entry)
    files[entry["file"]] = data
manifest["packages"] = packages
files["manifest.json"] = (json.dumps(manifest, indent=2) + "\n").encode()
files["README.txt"] = ("""COMPUTE 0.8.7-switching · LIB6 · ABI 1.4
Инженерная сборка для испытаний. Не прошла нулевые пороги CI по памяти и IRQ.
Физическая педаль не проверена. Во время смены пресетов есть потери USB Audio.
Перед испытанием сохраните полную резервную копию и проверьте способ восстановления.
Только для совместимого стенда с LIB6. Этот комплект не выполняет миграцию.
Legacy соответствует BlackBox_976 / UFS7. Modern соответствует BlackBox_977 / UFS8.
Проверьте профиль и SHA-256. Не меняйте профили местами.
Подробности в Draft PR #34 и docs/evidence/087-switching/report.html.
Build ID """ + manifest["build"] + "\n").encode()
files["SHA256SUMS"] = "".join(
    hashlib.sha256(v).hexdigest() + "  " + k + "\n" for k, v in files.items()
).encode()
with zipfile.ZipFile(target, "x") as out:
    for name, data in files.items():
        out.writestr(zipfile.ZipInfo(name), data, compress_type=zipfile.ZIP_DEFLATED)
with zipfile.ZipFile(target) as packed:
    assert not packed.testzip() and all(
        packed.read(n) == data for n, data in files.items()
    )
print(hashlib.sha256(target.read_bytes()).hexdigest(), target)
