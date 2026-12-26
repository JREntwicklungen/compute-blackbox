# SPDX-License-Identifier: GPL-3.0-only
"""Headless offline smoke check for the report."""

from pathlib import Path
import shutil
from playwright.sync_api import sync_playwright

with sync_playwright() as p:
    browser = p.chromium.launch(
        executable_path=shutil.which("chromium"), args=["--no-sandbox"]
    )
    page = browser.new_page(
        viewport={"width": 1280, "height": 870}, locale="ru-RU", offline=True
    )
    errors = []
    page.on("pageerror", lambda e: errors.append(str(e)))
    page.set_content(Path(__file__).with_name("report.html").read_text())
    assert not errors, errors
    assert page.locator("#timesTable tbody tr").count() == 12
    page.screenshot(path="build/switching.png")
    page.select_option("#group", "all")
    assert page.locator("#timesTable tbody tr").count() == 30
    page.select_option("#metric", "masked_ms_median")
    with page.expect_download() as downloaded:
        page.click("#export")
    assert len(downloaded.value.path().read_text().splitlines()) == 31
    for board in ("modern", "unified"):
        page.select_option("#board", board)
        for case in ("qq", "cold", "scene", "common", "pq"):
            page.select_option("#scenario", case)
            assert page.locator("#traceTable tbody tr").count() >= 2
    assert "107,875" in page.locator("#traceTable").inner_text()
    page.select_option("#quantum", "16")
    assert "QUADRAMASCHINE" in page.locator("#probeTable").inner_text()
    page.click("#cache summary")
    page.select_option("#pattern", "overflow")
    for value in page.locator("#waveCase option").evaluate_all(
        "els=>els.map(e=>e.value)"
    ):
        page.select_option("#waveCase", value)
    page.select_option("#waveCase", "qq/1")
    page.locator("#wave").screenshot(path="build/scope.png")
    page.select_option("#zoom", "up")
    page.set_viewport_size({"width": 390, "height": 800})
    assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
    assert len(page.locator("#ciTable tbody tr").all()) == 9
    assert not errors, errors
    browser.close()
    print("PASS offline, comparison, CSV export, both boards, all waveforms, mobile")
