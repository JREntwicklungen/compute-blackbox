# SPDX-License-Identifier: GPL-3.0-only
"""Install COMPUTE in Chromium. Only the OTA handoff and file picker are mocked.

Pass the path to the host lib6-store executable built from 0.8.9.
"""
import os
import shutil
import struct
import subprocess
import sys
from playwright.sync_api import sync_playwright
from lib6_connection import CURRENT, Pedal, connect_installer, expect_package


class Models(Pedal):
    def __init__(self, modern, old):
        super().__init__(modern, True, "0.8.9")
        self.target = Pedal(modern, True, CURRENT)
        self.writes = []
        self.new = False
        self.spawn(old)

    def spawn(self, binary):
        env = os.environ.copy()
        if self.new:
            env["UNMOUNTED_089"] = "1"
        self.process = subprocess.Popen([binary, "--storage"], env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE)

    def close(self):
        self.process.stdin.close()
        assert self.process.wait(timeout=10) == 0

    def handoff(self):
        assert not self.new
        self.close()
        self.new = True
        self.info = self.target.info
        self.spawn("build/host/lib6-store")

    def request(self, body):
        if body == [0] or body[0] == 9 and body[5] == 1:
            return super().request(body)
        if body[0] == 47:
            assert self.new, "reset before OTA"
            self.writes.append(body[5:7])
        self.process.stdin.write(struct.pack("<H", len(body)) + bytes(body))
        self.process.stdin.flush()
        length, = struct.unpack("<H", self.process.stdout.read(2))
        return list(self.process.stdout.read(length))


def verify(browser, modern, old):
    pedal = Models(modern, old)
    try:
        page, errors = connect_installer(browser, pedal, "0.8.9", True)
        expect_package(page, CURRENT, modern)
        page.route("https://**/*", lambda route: route.abort())
        page.expose_function("handoff", pedal.handoff)
        page.evaluate("""async () => {
          const url = performance.getEntriesByType("resource").find(r=>r.name.includes("/pxota.js")).name;
          const {Updater} = await import(url);
          window.showSaveFilePicker = async () => ({
            createWritable: async () => ({
              write: async blob => { window.saved = blob; },
              close: async () => { window.closedFile = true; }
            }),
            getFile: async () => { window.verified = true; return window.saved; }
          });
          Updater.prototype.installOn = async function (device) {
            if (!window.verified || !window.closedFile) throw Error("missing backup");
            const {content} = JSON.parse(await saved.text());
            if (content.llfx !== "1.5" || !content.banks[0].document) throw Error("missing original");
            device.link.close();
            await handoff();
          };
        }""")
        page.locator("#install").click()
        page.wait_for_function("() => document.querySelector('#install-progress').hidden", timeout=60000)
        msg = page.locator("#msg").inner_text()
        assert "Completed" in msg, (msg, page.locator("#log").text_content()[-650:], errors)
        assert not errors and pedal.writes == [[6, 9]], (errors, pedal.writes)
        print("PASS 0.8.9 Install, verified backup before handoff, first boot and Restore", pedal.product)
        page.close()
    finally:
        pedal.close()


if __name__ == "__main__":
    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path=shutil.which("chromium"))
        for modern in (False, True):
            verify(browser, modern, sys.argv[1])
        browser.close()
