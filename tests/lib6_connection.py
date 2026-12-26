# SPDX-License-Identifier: GPL-3.0-only
"""Capture version links, safe options, op 67 and panel events via USB and BLE."""

import json
from pathlib import Path
import shutil
import struct
from playwright.sync_api import sync_playwright, expect
from copilot_browser import EDITOR_CAPS, ORIGIN, PORTS, packed, serve
from editor_events_browser import EventPedal, connect


def manifest(version):
    return json.loads((Path("web/firmware") / version / "manifest.json").read_bytes())


class Pedal(EventPedal):
    def __init__(self, modern, six, version=None):
        super().__init__()
        self.product = ("BlackBox_" + str(974 + modern + 2 * six)).encode()
        self.version = version or ("0.8.6-lib6" if six else "0.8.5-lib6-proxy")
        profile = "Modern" if modern else "Legacy"
        build = manifest(self.version)["build"]
        abi = manifest(self.version)["llfxAbi"]
        self.info = (
            f"COMPUTE|{self.version}|{profile}|LIB{5 + six}|{abi}|{build}".encode()
        )
        self.bank = 0
        self.bank_count = 2

    def request(self, body):
        if body == [0]:
            return [0, 20, *self.product]
        op = body[0]
        if op == 9:
            return [*body[:7], 0, *(self.info if body[5] else EDITOR_CAPS)]
        if op == 5 and body[7:] == [2]:
            # Two banks of one page each plus the transaction page.
            entry = struct.pack("<IIIBBBH20s", 101, 1, 1, 0, 0, 0, 3840, b"Effect A")
            return [*body[:7], 0, *struct.pack("<IBBB", 1, 148, 144, 0), *entry]
        if op == 67:
            assert body[7] == 0
            idx = body[8]
            name = (b"DEFAULT", b"Live")[idx] if idx < 2 else b""
            uid = idx + 1 if name else 0
            counts = (self.bank_count, 1) if name else (0, 0)
            data = struct.pack("<IIBBBBBB", self.rev, uid, self.bank, *counts, 144, 0, 1)
            return [*body[:7], 0, *data, *name]
        response = super().request(body)
        if op == 35 and body[5] == 8 and len(response) > 20:
            response[12:16] = self.rev.to_bytes(4, "little")
            response[20:24] = (144*3840).to_bytes(4, "little")
        return response

    def usb(self, frame):
        if frame == [240, 0, 50, 69, 0, 0, 0, 64, 127, 247]:
            p = self.product.ljust(27, b"\0")
            return packed(bytes([0, 89, 17, 27, 0, 0]) + p + bytes([~sum(p) & 255]))
        return super().usb(frame)


def connect_installer(browser, model, target):
    page = browser.new_page(viewport={"width": 390, "height": 844})
    errors = []
    page.on("pageerror", lambda exc: errors.append(str(exc)))
    page.route(ORIGIN + "/**", serve)
    page.expose_function("modelWire", model.usb)
    # Deliver the fixed handshake locally, independent of Python scheduling
    # latency during the 300 ms multi-input discovery window.
    frame = [240, 0, 50, 69, 0, 0, 0, 64, 127, 247]
    ports = PORTS.replace(
        "modelWire(Array.from(frame))",
        f"(String(frame)===String({frame})?Promise.resolve({model.usb(frame)}):modelWire(Array.from(frame)))",
    )
    page.add_init_script("(" + ports + ")()")
    page.goto(ORIGIN + "/index.html?version=" + target)
    expect(page.locator("#firmware-version")).to_have_value(target)
    expect(page.locator("#pkgver")).to_have_text("COMPUTE " + target, timeout=20000)
    page.locator("#connect").click()
    expect(page.locator("#d-fw")).to_have_text(
        "COMPUTE " + model.version, timeout=15000
    )
    # The identity arrives before the Modern manifest is fetched and verified.
    expect(page.locator("#state")).to_have_text("Connected", timeout=15000)
    expect(page.locator("#pkgver")).to_have_text("COMPUTE " + target)
    return page, errors


def expect_package(page, target, modern):
    loaded = page.evaluate(
        "performance.getEntriesByType('resource').map(e=>new URL(e.name).pathname)"
    )
    package = manifest(target)["packages"][int(modern)]
    assert package["profile"] == ("Modern" if modern else "Legacy")
    assert any(url.endswith("/" + package["file"]) for url in loaded)


def same_lib6_update(browser, modern):
    previous, experimental, recommended = "0.8.6-lib6", "0.8.7-switching", "0.8.8"
    for installed, target in ((previous, experimental), (experimental, previous),
                              (previous, recommended), (experimental, recommended),
                              (recommended, previous), (recommended, experimental),
                              (recommended, recommended)):
        pedal = Pedal(modern, True, installed)
        if installed == target:
            pedal.info = pedal.info.rsplit(b"|", 1)[0] + b"|e8e465483ed3"
        page, errors = connect_installer(browser, pedal, target)
        expect_package(page, target, modern)
        expect(page.locator("#migration-note")).to_be_hidden()
        expect(page.locator("#clean-install-note")).to_be_hidden()
        expect(page.locator("#install")).to_have_text("Install COMPUTE")
        expect(page.locator("#install")).to_be_enabled()
        for option in ("clean-install", "basic-modules"):
            expect(page.locator("#" + option)).to_be_enabled()
            expect(page.locator("#" + option)).not_to_be_checked()
        if installed != target and recommended in (installed, target):
            warnings = []
            def cancel(dialog):
                warnings.append(dialog.message)
                dialog.dismiss()
            page.on("dialog", cancel)
            page.locator("#install").click()
            assert len(warnings) == 1 and "Micro Preset" in warnings[0]
            assert ("downgrading" in warnings[0]) == (installed == "0.8.8")
            expect(page.locator("#install")).to_be_enabled()
        assert not errors, errors
        page.close()


def installer(browser, modern, six, target):
    page, errors = connect_installer(browser, Pedal(modern, six), target)
    note = page.locator("#migration-note")
    expect(note).to_be_visible()
    expect(note).to_contain_text("Charge the pedal")
    expect(note).to_contain_text("verify a backup before writing")
    for key in ("clean-install", "basic-modules"):
        expect(page.locator("#" + key)).to_be_disabled()
        expect(page.locator("#" + key)).not_to_be_checked()
    expect(page.locator("#install")).to_be_enabled()
    expect_package(page, target, modern)
    if target not in ("0.8.6-lib6", "0.8.3-fix"):
        assert not errors, errors
        page.close()
        return
    same_layout="0.8.6-lib6" if six else "0.8.3-fix"
    picker=page.locator("#firmware-version")
    basic=page.locator("#basic-modules")
    clean=page.locator("#clean-install")
    picker.select_option(same_layout)
    expect(page.locator("#pkgver")).to_have_text("COMPUTE " + same_layout)
    expect(note).to_be_hidden()
    expect(basic).to_be_enabled()
    expect(basic).not_to_be_checked()
    expect(clean).to_be_enabled()
    expect(clean).not_to_be_checked()
    page.locator("#mode-label summary").click()
    basic.check()
    clean.check()
    expect(page.locator("#install")).to_have_text("Clean Install")
    picker.select_option(target)
    expect(page.locator("#pkgver")).to_have_text("COMPUTE " + target)
    expect(note).to_be_visible()
    expect(page.locator("#install")).to_have_text("Install COMPUTE")
    for option in (clean,basic):
        expect(option).to_be_disabled()
        expect(option).not_to_be_checked()
    assert not errors, errors
    page.close()


def editor(browser, ble):
    model = Pedal(ble, True)
    page, errors = connect(browser, ble, model)
    choices = page.locator("#bank-list")
    expect(choices).to_have_value("0")
    expect(choices.locator("option")).to_have_count(2)
    model.bank = 1
    model.rev += 1
    model.emit(page, ble)
    expect(choices).to_have_value("1", timeout=12000)
    expect(page.locator("#pedal-version")).to_have_text("COMPUTE 0.8.6-lib6")
    if page.locator("body.inspecting").count():
        page.locator("#block .close-effect").click()
    page.locator("#tab-memory").click()
    tiles = page.locator('#memory-map [data-kind="bank"]')
    expect(tiles).to_have_count(2)
    expect(page.locator("#memory-used")).to_have_text("11.25 KiB")
    expect(page.locator("#memory-free")).to_have_text("540.0 KiB")
    expect(page.locator("#memory-reserved")).to_have_text("3.75 KiB")
    live = tiles.filter(has_text="Live")
    expect(live).to_contain_text("2/40")
    # A save in an existing page changes the count without allocating more space.
    model.bank_count = 3
    model.rev += 1
    model.emit(page, ble)
    expect(live).to_contain_text("3/40", timeout=12000)
    expect(page.locator("#memory-used")).to_have_text("11.25 KiB")
    assert not errors, errors
    page.close()


if __name__ == "__main__":
    with sync_playwright() as pw:
        chrome = pw.chromium.launch(executable_path=shutil.which("chromium"))
        for modern in (False, True):
            same_lib6_update(chrome, modern)
            installer(chrome, modern, False, "0.8.6-lib6")
            for target in ("0.8.5-lib6-proxy", "0.8.4-dma", "0.8.3-fix"):
                installer(chrome, modern, True, target)
            editor(chrome, modern)
        print(
            "PASS Legacy and Modern version links, guarded LIB transitions, panel events on USB and BLE"
        )
