# SPDX-License-Identifier: GPL-3.0-only
"""Load an unpublished UI4 image only into the local Demo Editor test."""
import shutil
from pathlib import Path
from urllib.parse import urlparse
from playwright.sync_api import expect, sync_playwright
from copilot_browser import ORIGIN, WEB, serve


def run():
    image = Path("build/host/fixtures/UI4.llfx").read_bytes()
    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path=shutil.which("chromium"))
        page = browser.new_page(has_touch=True, viewport={"width": 1280, "height": 900})
        errors = []
        page.on("pageerror", lambda e: errors.append(str(e)))

        def route(r):
            path = urlparse(r.request.url)
            if path.path == "/demo-page.js":
                src = (WEB / "demo-page.js").read_text()
                start = src.index("    const names=")
                end = src.index("} catch", start)
                src = src[:start] + "  pedal.seed([pedal.install(Uint8Array.from(" + str(list(image)) + "))]);\n" + src[end:]
                src += """
window.finishLearn=()=>{
  const [,slot,field]=window.learn;
  pedal.working.maps[0]=[slot,field,71,0,0,0,0,0];
  window.learn=[0,0,0];
  pedal.change();document.dispatchEvent(new Event("visibilitychange"));
};
"""
                return r.fulfill(body=src, content_type="text/javascript")
            if path.path == "/demo-pedal.js":
                # Stand in for a connected pedal that acknowledges Learn and reports it on page 13.
                src = (WEB / "demo-pedal.js").read_text().replace(
                    "case edit.param: {", "case edit.learn: window.learn=Array.from(data); this.change(false); return; case edit.param: {"
                ).replace("...this.globalCc.slice(0,8),0,0,0,", "...this.globalCc.slice(0,8),...(window.learn||[0,0,0]),")
                return r.fulfill(body=src, content_type="text/javascript")
            return serve(r) if r.request.url.startswith(ORIGIN+"/") else r.abort()

        page.route("**/*", route)
        page.goto(ORIGIN+"/demo.html")
        page.locator('article[data-slot="0"] .tsel').click(timeout=6000)
        grid = page.locator(".ui4")
        expect(grid.locator("tr")).to_have_count(4)
        expect(grid.locator("td")).to_have_count(12)
        expect(grid.locator(".ui4-dial")).to_have_count(14)
        knob = grid.locator(".ui4-dial").first
        expect(grid.locator("h4").first).to_have_css("color", "rgb(54, 201, 214)")
        expect(knob).to_have_css("--accent", "#36c9D6")
        expect(grid.locator("table").first).to_have_css("--accent", "rgb(165,32,255)")
        learn = page.locator("#block .midi-learn")
        expect(learn).to_have_count(1)
        expect(learn).to_have_text("MIDI Learn")
        expect(learn).to_be_disabled()
        learn.evaluate("b=>b.disabled=false")
        learn.click()
        grid.locator('[data-control-index="4"] .learn-target').tap()
        expect(grid.locator('[data-control-index="4"].learn-armed')).to_have_count(1)
        assert page.evaluate("window.learn") == [1, 0, 4]
        expect(grid.locator("select").first).to_have_value("0")
        learn.click()
        expect(learn).to_have_text("MIDI Learn")
        assert page.evaluate("window.learn") == [0, 0, 0]
        learn.click()
        page.keyboard.press("Escape")
        expect(grid.locator(".learn-target")).to_have_count(0)
        value = knob.locator("input")
        knob.scroll_into_view_if_needed()
        box = knob.bounding_box()
        x, y = box["x"]+20, box["y"]+20
        page.mouse.move(x, y)
        page.mouse.down()
        page.mouse.move(x, y-38, steps=6)
        page.mouse.up()
        expect(value).not_to_have_value("50")
        grid.get_by_text("P000", exact=True).click()
        expect(value).to_have_value("50")
        grid.get_by_role("switch").tap()
        expect(grid.get_by_role("switch")).to_have_attribute("aria-checked","true")
        grid.get_by_role("button", name="C", exact=True).click()
        expect(grid.get_by_role("button", name="C", exact=True)).to_have_attribute("aria-pressed","true")
        page.set_viewport_size({"width":390, "height":844})
        page.locator('article[data-slot="0"] .tsel').click()
        expect(grid.locator("table")).to_be_visible()
        assert grid.evaluate("e=>e.scrollWidth<=e.clientWidth+1")
        learn.evaluate("b=>b.disabled=false")
        learn.tap()
        grid.locator('[data-control-index="43"] .learn-target').tap()
        expect(grid.locator(".learn-armed")).to_have_count(1)
        assert page.evaluate("window.learn") == [1, 0, 43]
        expect(grid.locator('[data-control-index="43"] input')).to_have_value("50")
        page.evaluate("window.finishLearn()")
        expect(learn).to_have_text("MIDI Learn")
        expect(grid.locator('[data-control-index="43"]')).to_have_attribute("data-cc","CC 71")
        grid.locator("summary").click()
        expect(grid.get_by_text("P061", exact=True)).to_be_visible()
        assert not errors, errors
        print("PASS UI4 controls, pointer, touch, reset, table and mobile layout")
        browser.close()


if __name__ == "__main__":
    run()
