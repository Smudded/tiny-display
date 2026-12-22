#!/usr/bin/env python3
"""Web page for choosing what the display shows. Run it, then open http://localhost:8765"""
import argparse
import io
import json
import re
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from PIL import Image

from marquee import Marquee
from tinydisplay import DisplayError, TinyDisplay, canvas_size

HERE = Path(__file__).resolve().parent
SETTINGS_FILE = HERE / "settings.json"
DEFAULTS = {
    "screen": "marquee",
    "text": "Hello from tiny display ✨",
    "color": "#ffb000",
    "background": "#000000",
    "points": 96,
    "speed": 90,  # pixels per second
    "rotation": 90,
    "liquid_color": "#1e90ff",
    "liquid_level": 40,  # percent full
    "brightness": 80,
}
RANGES = {"points": (20, 160), "speed": (0, 300), "brightness": (5, 100), "liquid_level": (5, 70)}
MAX_TEXT = 500
MAX_FPS = 60


def validate(changes):
    """Return the changes if every one is acceptable, else raise ValueError."""
    if not isinstance(changes, dict):
        raise ValueError("expected an object")
    for key, value in changes.items():
        if key == "text":
            ok = isinstance(value, str) and len(value) <= MAX_TEXT
        elif key == "screen":
            ok = value in ("marquee", "liquid")
        elif key in ("color", "background", "liquid_color"):
            ok = isinstance(value, str) and re.fullmatch(r"#[0-9a-fA-F]{6}", value)
        elif key == "rotation":
            ok = type(value) is int and value in (0, 90, 180, 270)
        elif key in RANGES:
            ok = type(value) is int and RANGES[key][0] <= value <= RANGES[key][1]
        else:
            raise ValueError(f"unknown setting: {key}")
        if not ok:
            raise ValueError(f"invalid {key}")
    return changes


class Controller:
    """Owns the settings and the thread that draws them on the display."""

    def __init__(self, port=None):
        self._port = port
        self._lock = threading.Lock()
        self.settings = dict(DEFAULTS)
        try:
            self.settings.update(validate(json.loads(SETTINGS_FILE.read_text())))
        except FileNotFoundError:
            pass
        except ValueError as e:
            print(f"ignoring {SETTINGS_FILE.name}: {e}")
        self.frame = None
        self.fps = 0
        self.error = "connecting"
        self.frame_wanted = 0  # when the preview was last asked for
        self._sent = {}
        self._marquee = self._look = None
        self._offset, self._moved = 0.0, 0
        self._count, self._counted_from = 0, 0

    def update(self, changes):
        validate(changes)
        with self._lock:
            self.settings = {**self.settings, **changes}
            temporary = SETTINGS_FILE.with_suffix(".tmp")
            temporary.write_text(json.dumps(self.settings, indent=2, ensure_ascii=False))
            temporary.replace(SETTINGS_FILE)

    def status(self):
        return {"settings": self.settings, "connected": self.error is None, "error": self.error, "fps": round(self.fps)}

    def run(self):
        display, retry_at = None, 0
        while True:
            start = time.monotonic()
            settings = self.settings
            try:
                if display is None and start >= retry_at:
                    display = TinyDisplay(self._port)
                    self._sent, self.error = {}, None
                if display:
                    self._send_once(display.brightness, settings["brightness"])
                if settings["screen"] == "liquid":
                    pause = self._liquid(display, settings)
                else:
                    pause = self._scroll(display, settings)
            except (DisplayError, OSError) as e:
                if display:
                    display.close()
                display, retry_at, self.error = None, time.monotonic() + 2, str(e)
                pause = 0
            time.sleep(max(0.001, pause - (time.monotonic() - start)))

    def _send_once(self, method, *args):
        """Call a display method unless it was last called with the same arguments."""
        if self._sent.get(method.__name__) != args:
            method(*args)
            self._sent[method.__name__] = args

    def _liquid(self, display, s):
        """The board draws the liquid itself, so only pass on settings and fetch the preview."""
        if not display:
            self.frame, self.fps = Image.new("RGB", (86, 160)), 0
            return 0.1
        self._send_once(display.liquid, s["liquid_color"], s["liquid_level"])
        now = time.monotonic()
        if now - self.frame_wanted < 2:
            self.frame = display.snapshot()
        if now - self._counted_from >= 1:
            self.fps = float(re.search(r"liquid_fps=([\d.]+)", display.info()).group(1))
            self._counted_from = now
        return 0.1

    def _scroll(self, display, s):
        self._sent.pop("liquid", None)
        look = (s["text"], canvas_size(s["rotation"]), s["points"], s["color"], s["background"])
        if look != self._look:
            self._marquee, self._look = Marquee(*look), look
        now = time.monotonic()
        # After a stall, carry on from where the text was instead of jumping ahead.
        self._offset = (self._offset + s["speed"] * min(now - self._moved, 0.1)) % self._marquee.period
        self._moved = now
        self.frame = self._marquee.frame(self._offset)
        if display:
            display.rotation = s["rotation"]
            display.show(self.frame)
            self._count += 1
        if now - self._counted_from >= 1:
            self.fps = self._count / (now - self._counted_from)
            self._count, self._counted_from = 0, now
        return 1 / MAX_FPS


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    controller = None
    hosts = ()

    def _send(self, status, body, kind="application/json"):
        if kind == "application/json":
            body = json.dumps(body).encode()
        self.send_response(status)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def _allowed(self):
        # Keep other websites open in the browser from reaching this server.
        origin = self.headers.get("Origin")
        if self.headers.get("Host") in self.hosts and (not origin or origin.split("://")[-1] in self.hosts):
            return True
        self.close_connection = True
        self._send(403, {"error": "forbidden"})
        return False

    def do_GET(self):
        if not self._allowed():
            return
        path = self.path.split("?")[0]
        if path == "/":
            self._send(200, (HERE / "web.html").read_bytes(), "text/html; charset=utf-8")
        elif path == "/api/status":
            self._send(200, self.controller.status())
        elif path == "/api/frame.png" and self.controller.frame:
            self.controller.frame_wanted = time.monotonic()
            png = io.BytesIO()
            self.controller.frame.save(png, "PNG", compress_level=1)
            self._send(200, png.getvalue(), "image/png")
        else:
            self._send(404, {"error": "not found"})

    def do_PATCH(self):
        if not self._allowed():
            return
        try:
            length = int(self.headers.get("Content-Length", 0))
            if self.path != "/api/settings" or not 0 < length <= 10000:
                raise ValueError("bad request")
            self.controller.update(json.loads(self.rfile.read(length)))
        except ValueError as e:
            self.close_connection = True
            self._send(400, {"error": str(e)})
        else:
            self._send(200, self.controller.status())

    def log_message(self, *args):
        pass


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--http-port", type=int, default=8765)
    parser.add_argument("--port", help="serial port of the display (default: find it)")
    args = parser.parse_args()

    Handler.controller = Controller(args.port)
    Handler.hosts = (f"localhost:{args.http_port}", f"127.0.0.1:{args.http_port}")
    server = ThreadingHTTPServer(("127.0.0.1", args.http_port), Handler)
    server.daemon_threads = True
    threading.Thread(target=server.serve_forever, daemon=True).start()
    print(f"Open http://localhost:{args.http_port} (Ctrl-C to stop)", flush=True)
    try:
        Handler.controller.run()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
