#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Launch the local testing installer. Only the browser can start an update."""

from hashlib import sha256
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import mimetypes
from pathlib import Path
from socket import AF_INET6
import subprocess
import sys
from urllib.parse import parse_qs, unquote, urlencode, urlsplit

WEB = Path(__file__).resolve().parents[1] / "web"
VERSION = "0.9.9-alpha.clock.1"


def verify():
    folder = WEB / "firmware" / VERSION
    manifest = (folder / "manifest.json").read_bytes()
    catalog = (WEB / "catalog.js").read_bytes()
    testing = catalog.decode().partition("const testing = [\n")[2].partition("];")[0]
    pin = f'  release("{VERSION}", "{sha256(manifest).hexdigest()}"),'
    if pin not in testing.splitlines():
        raise ValueError("Testversion fehlt im Katalog oder die Prüfsumme stimmt nicht.")
    meta = json.loads(manifest)
    if meta["version"] != VERSION or sorted(p["profile"] for p in meta["packages"]) != ["Legacy", "Modern"]:
        raise ValueError("Ungültiges Firmware-Paar.")
    for entry in meta["packages"]:
        name = entry["file"]
        if Path(name).name != name or sha256((folder / name).read_bytes()).hexdigest() != entry["sha256"]:
            raise ValueError(f"Ungültiges Paket {name}")
    return meta["build"], catalog


class LoopbackV6(ThreadingHTTPServer):
    address_family = AF_INET6


class Installer(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.headers.get("Host") != self.server.origin:
            return self.send_error(403)
        url = urlsplit(self.path)
        path = (WEB / (unquote(url.path).lstrip("/") or "index.html")).resolve()
        if WEB not in path.parents or not path.is_file():
            return self.send_error(404)
        if path == WEB / "index.html":
            query = parse_qs(url.query, keep_blank_values=True)
            if "version" not in query:  # Keep the testing pin on the recovery link.
                self.send_response(302)
                self.send_header("Location", "/?" + urlencode(dict(query, version=VERSION), doseq=True))
                self.end_headers()
                return
            if query["version"] != [VERSION]:
                return self.send_error(400, "Use the testing URL printed in Terminal")
        if path == WEB / "catalog.js":
            data = self.server.catalog
        elif path == WEB / "telemetry.js":
            data = (b"export function bindTelemetryPreference(c){if(c){c.checked=false;c.disabled=true}}"
                    b"export function firmwareInstalled(){} export function moduleInstalled(){}")
        else:
            data = path.read_bytes()
        self.send_response(200)
        self.send_header("Content-Type", mimetypes.guess_type(path.name)[0] or "application/octet-stream")
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(data)

    def log_message(self, *args):
        pass


if __name__ == "__main__":
    try:
        build, catalog = verify()
        try:
            server = ThreadingHTTPServer(("127.0.0.1", 0), Installer)
            host = "127.0.0.1"
        except OSError:
            server = LoopbackV6(("::1", 0), Installer)
            host = "[::1]"
        with server:
            server.catalog = catalog
            server.origin = f"{host}:{server.server_port}"
            url = f"http://{server.origin}/?version={VERSION}"
            print(f"COMPUTE {VERSION} · Testbuild {build}\n{url}", flush=True)
            print(f"USB-Messung nach der Installation – http://{server.origin}/usb-audio.html")
            print("Fenster bis zum Ende der Messung offen lassen. Danach mit Ctrl+C beenden.")
            if sys.platform == "darwin" and "--no-browser" not in sys.argv:
                if subprocess.run(["open", "-a", "Google Chrome", url]).returncode:
                    print("Bitte den Link in Chrome oder Edge öffnen.")
            server.serve_forever()
    except KeyboardInterrupt:
        pass
    except (OSError, KeyError, ValueError, TypeError) as error:
        sys.exit(f"Start abgebrochen – {error}")
