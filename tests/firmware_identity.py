# SPDX-License-Identifier: GPL-3.0-only
"""Read the running firmware over fake USB and fragmented BLE in Chromium."""
import shutil
import subprocess
from playwright.sync_api import expect, sync_playwright
from copilot_browser import EDITOR_CAPS, ORIGIN, PORTS, packed, serve
from editor_events_browser import EventPedal
from wireless_editor_browser import GATT

identity = b"BlackBox_975"
default_version = subprocess.check_output(
    ["node", "--input-type=module", "-e",
     'import {defaultVersion} from "./web/catalog.js"; console.log(defaultVersion)'],
    text=True,
).strip()


class ModernPedal(EventPedal):
    def __init__(self, version, layout):
        super().__init__()
        self.info = f"COMPUTE|{version}|Modern|{layout}|1.4|feed1234beef".encode()
        self.requests = []

    def request(self, body):
        if body == [0]:
            return [0, 20, *identity]
        op, index = body[0], int.from_bytes(body[5:7], "little")
        self.requests.append((op, index))
        if op == 9:
            return [*body[:7], 0, *(self.info if index else EDITOR_CAPS)]
        return super().request(body)

    def wire(self, frame):
        if frame == [240, 0, 50, 69, 0, 0, 0, 64, 127, 247]:
            payload = identity.ljust(27, b"\0")
            return packed(bytes([0, 89, 17, len(payload), 0, 0]) + payload + bytes([~sum(payload) & 255]))
        return super().usb(frame)

def check(browser, editor, wireless=False, version=default_version, layout="LIB5", reject=False):
    model = ModernPedal(version, layout)
    page = browser.new_page(viewport={"width": 390, "height": 850})
    errors = []
    page.on("pageerror", lambda e: errors.append(str(e)))
    page.route("**/*", lambda route: route.abort())
    page.route(ORIGIN + "/**", serve)
    if wireless:
        page.expose_function("modelRequest", model.request)
        setup = GATT.replace("COMPUTE-0123", "COMPUTE").replace(
            'options.filters[0].namePrefix!=="COMPUTE-"', '!options.filters.some(f=>f.name==="COMPUTE")')
    else:
        page.expose_function("modelWire", model.wire)
        setup = PORTS.replace('name:"COMPUTE"', 'name:"Studio A"', 1).replace('name:"COMPUTE"', 'name:"Port B"')
        setup = setup.replace("window.unplug=", """
          access.inputs.set("controller",{...input,id:"controller",name:"Keys"});
          window.unplug=""")
    page.add_init_script("window.modern=true;("+setup+")()")
    page.goto(ORIGIN + ("/editor.html" if editor else "/index.html?version=" + default_version))
    page.locator("#connect").click()
    if wireless:
        expect(page.locator("#state")).to_contain_text("Confirm on pedal")
        page.evaluate("window.decide(1)")
    if reject:
        expect(page.locator("#state")).to_contain_text("Install COMPUTE 0.8.0-alpha")
        expect(page.locator("#live-new")).to_be_disabled()
        expect(page.locator("#connect")).to_have_text("Connect")
        assert model.requests == [(9, 0), (9, 1)], model.requests
        assert not errors, errors
        page.close()
        return
    label = page.locator("#pedal-version" if editor else "#d-fw")
    expect(label).to_have_text("COMPUTE " + version)
    expect(label).to_be_visible()
    if editor:
        expect(page.locator("#nam-backup")).to_have_count(0)
        expect(page.locator("#live-new")).to_be_enabled()
        page.locator("#tab-settings").click()
        assert page.locator("#diag-hwdsp").evaluate("option=>option.disabled && option.hidden")
        expect(page.locator("#firmware-details")).to_contain_text("Profile: Modern")
        expect(page.locator("#firmware-details")).to_contain_text("Protocol ID: BlackBox_975")
    else:
        expect(page.locator("#pkgver")).to_have_text("COMPUTE " + default_version)
        expect(page.locator("#firmware-details")).to_have_count(0)
        picker = page.locator("#firmware-version")
        expect(picker).to_have_value(default_version)
        expect(picker.locator("option")).to_have_text(["0.8.6-lib6 · Recommended", "0.8.8 · Experimental", "0.8.7-switching · Experimental", default_version + " · LIB5 Legacy"])
        expect(page.locator("#version-control")).to_be_visible()
        expect(page.locator("#advanced-options #nam-backup")).to_have_count(0)
        expect(page.locator("#basic-modules")).not_to_be_checked()
        if layout == "LIB5":
            expect(page.locator("#clean-install")).not_to_be_checked()
            expect(page.locator("#keep-data")).to_be_visible()
            expect(page.locator("#install")).to_have_text("Install COMPUTE")
            expect(page.locator("#install")).to_be_enabled()
        else:
            expect(page.locator("#clean-install")).to_be_checked()
            expect(page.locator("#keep-data")).to_be_hidden()
    scripts = page.evaluate("""() => performance.getEntriesByType('resource')
        .map(r=>new URL(r.name).pathname).filter(name=>name.endsWith('.js'))""")
    assert len(set(scripts)) == len(scripts), scripts
    assert "/nam-backup.js" not in scripts and "/foot-compat.js" not in scripts and "/firmware-archive.js" not in scripts
    assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
    assert not errors, errors
    page.close()


def installer_choices(browser, origin=ORIGIN, local=True):
    labels = ["0.8.6-lib6 · Recommended", "0.8.8 · Experimental", "0.8.7-switching · Experimental", "0.8.3-fix · LIB5 Legacy"]
    page_url = origin + ("/index.html" if local else "/")
    for query, version in (
        ("", "0.8.6-lib6"),
        ("?version=0.8.6-lib6", "0.8.6-lib6"),
        ("?version=0.8.8", "0.8.8"),
        ("?version=0.8.7-switching", "0.8.7-switching"),
        ("?version=0.8.3-fix", "0.8.3-fix"),
        ("?version=0.8.4-dma", "0.8.4-dma"),
        ("?version=0.8.5-lib6-proxy", "0.8.5-lib6-proxy"),
        ("?version=unknown", "0.8.6-lib6"),
    ):
        page = browser.new_page(viewport={"width": 390, "height": 850})
        errors = []
        page.on("pageerror", lambda error: errors.append(str(error)))
        if local:
            page.route(ORIGIN + "/**", serve)
        page.goto(page_url + query)
        picker = page.locator("#firmware-version")
        basic = page.locator("#basic-modules")
        clean = page.locator("#clean-install")
        status = page.locator("#pkgver")
        expect(status).to_have_text("COMPUTE " + version)
        expect(picker).to_have_value(version)
        expect(picker.locator("option:not([hidden])")).to_have_text(labels)
        if not query:
            page.locator("#advanced-options summary").first.click()
            expect(page.locator("#advanced-options #nam-backup")).to_have_count(0)
            expect(page.locator("#backup")).to_be_visible()
            expect(page.locator("#restore")).to_be_visible()
        if version in ("0.8.4-dma", "0.8.5-lib6-proxy"):
            expect(picker.locator("option:checked[hidden][disabled]")).to_have_count(1)
        expect(basic).to_be_enabled()
        expect(basic).not_to_be_checked()
        expect(clean).not_to_be_checked()
        expect(page.locator("#install")).to_be_disabled()
        basic.check()
        other = "0.8.3-fix" if version == "0.8.6-lib6" else "0.8.6-lib6"
        picker.select_option(other)
        expect(status).to_have_text("COMPUTE " + other)
        expect(picker.locator("option")).to_have_text(labels)
        expect(page).to_have_url(page_url + "?version=" + other)
        expect(basic).not_to_be_checked()
        expect(clean).not_to_be_checked()
        assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
        assert not errors, errors
        page.close()


if __name__ == "__main__":
    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path=shutil.which("chromium"))
        installer_choices(browser)
        check(browser, False, version="0.4.0-rc.1", layout="LIB4")
        check(browser, False, version="0.7.9")
        check(browser, False, version="0.8.1")
        check(browser, False, version="0.8.2-dma")
        check(browser, False, version="0.8.3")
        check(browser, False, version="0.8.4-dma")
        check(browser, False, version="0.8.5-lib6-proxy")
        check(browser, False, version=default_version)
        for wireless in (False, True):
            check(browser, True, wireless, version="0.7.15-ble", reject=True)
            check(browser, True, wireless, version="0.8.0-alpha")
            check(browser, True, wireless, version="0.8.1")
            check(browser, True, wireless, version="0.8.2-dma")
            check(browser, True, wireless, version="0.8.3")
            check(browser, True, wireless, version="0.8.4-dma")
            check(browser, True, wireless, version="0.8.5-lib6-proxy")
            check(browser, True, wireless, version=default_version)
        print("PASS Chromium installer, renamed MIDI ports, editor USB and BLE firmware identity")
