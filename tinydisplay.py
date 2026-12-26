#!/usr/bin/env python3
"""Drive a Waveshare ESP32-S3-LCD-1.47B as a USB display (needs the firmware in ./firmware).

    from tinydisplay import TinyDisplay
    with TinyDisplay() as d:
        d.show(any_pillow_image)
"""
import argparse
import errno
import json
import struct
import sys
import time
import zlib
from pathlib import Path

try:
    import fcntl
    import termios
except ImportError:  # Windows, where a port always has one user
    termios = None

import numpy as np
import serial
from PIL import Image, ImageColor, ImageDraw, ImageFont, ImageOps, ImageSequence
from serial.tools import list_ports

WIDTH, HEIGHT = 172, 320
INFO, RAW, ZLIB, BACKLIGHT, LIQUID, SNAPSHOT, STICKMAN, MARQUEE, SPEED, SAVE, SHOW, MAZE, ROOM, IRIDESCENT, WORLD, CHRONICLE, TRICK, PET, BOAT = range(19)
BOATS = ("none", "row", "sail", "cruise", "submarine")  # as in firmware/src/boat.h
# What the stick figure can be asked to do, as in firmware/src/stickman.h
TRICKS = dict(walk=1, stretch=2, fist=3, gum=4, bubbles=5, soccer=6, paddle=7, dog=8, throw=9, trip=10, lift=16, turn=17, paint=18,
              hat=19, fireworks=20, rainbow=21, butterflies=22, nova=23, glow=24,
              read=25, tv=26, cook=27, nap=28, clean=29, relax=30, eat=31, out=32)
BLOCK, MAX_MESSAGE = 64, 3_000_000  # as in marquee.h
USB_ID = (0x303A, 0x1001)  # Espressif USB serial/JTAG


class DisplayError(RuntimeError):
    pass


class TooLong(ValueError):
    pass


def palettes():
    """The colours of the iridescent screen, by name, from the app."""
    text = (Path(__file__).parent / "app" / "palettes.js").read_text(encoding="utf-8")
    return json.loads(text[text.index("{"):text.rindex("}") + 1])


def rgb565(image):
    rgb = np.asarray(image.convert("RGB")).astype(np.uint16)
    return (rgb[..., 0] >> 3) << 11 | (rgb[..., 1] >> 2) << 5 | rgb[..., 2] >> 3


def canvas_size(rotation):
    return (HEIGHT, WIDTH) if rotation in (90, 270) else (WIDTH, HEIGHT)


class TinyDisplay:
    """rotation is degrees counter-clockwise; 90 and 270 give a 320x172 landscape canvas."""

    def __init__(self, port=None, rotation=0):
        if rotation not in (0, 90, 180, 270):
            raise ValueError("rotation must be 0, 90, 180 or 270")
        self.rotation = rotation  # may be changed at any time
        self._last = None  # what the panel currently shows, as an RGB565 array
        port = port or self._find_port()
        try:
            self._serial = serial.Serial(port, 115200, timeout=0.5, write_timeout=5, exclusive=True)
            if termios:  # the above keeps out only programs that ask; this keeps out all of them
                fcntl.ioctl(self._serial.fd, termios.TIOCEXCL)
        except serial.SerialException as e:
            if e.errno in (errno.EAGAIN, errno.EBUSY):
                raise DisplayError("the display is in use by another program (is the Tiny Display app open?)") from None
            raise
        try:
            self._connect()
        except BaseException:
            self._serial.close()
            raise

    @property
    def size(self):
        return canvas_size(self.rotation)

    @staticmethod
    def _find_port():
        ports = [p.device for p in list_ports.comports() if (p.vid, p.pid) == USB_ID]
        if not ports:
            raise DisplayError("no display found: is the board plugged in?")
        if len(ports) > 1:
            raise DisplayError(f"several Espressif boards found, pass a port: {', '.join(ports)}")
        return ports[0]

    def _connect(self):
        # The board may be booting, so keep asking and ignore its boot messages.
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            self._serial.reset_input_buffer()
            try:
                self.info()
                return
            except (DisplayError, serial.SerialTimeoutException):
                time.sleep(0.1)
        raise DisplayError(f"{self._serial.port} did not answer: has the firmware been flashed?")

    def _command(self, cmd, arg=0, rect=(0, 0, 0, 0), payload=b"", timeout=2):
        header = struct.pack("<4sBB4HII", b"TDSP", cmd, arg, *rect, len(payload), zlib.crc32(payload))
        self._serial.write(header + payload)
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            line = self._serial.readline()
            if line.startswith(b"TDSP OK"):
                return line[7:].decode("ascii", "replace").strip()
            if line.startswith(b"TDSP ERR"):
                raise DisplayError(line[9:].decode("ascii", "replace").strip())
        raise DisplayError("no reply")

    def info(self):
        return self._command(INFO)

    def brightness(self, percent):
        self._command(BACKLIGHT, arg=round(max(0, min(100, percent)) * 255 / 100))

    def liquid(self, color="#1e90ff", level=40, boat="none"):
        """Switch to the board's own liquid simulation; level is how full the box is, 0 to 70 percent, boat one of BOATS."""
        self._last = None
        self._command(BOAT, arg=1, payload=bytes((BOATS.index(boat),)))
        self._command(LIQUID, payload=bytes((*ImageColor.getrgb(color)[:3], level)))

    def stickman(self, color="#f4f1e8", objects=5):
        """Switch to the board's stick figure; objects is how many things fly around him, 0 to 8."""
        self._last = None
        self._command(STICKMAN, payload=bytes((*ImageColor.getrgb(color)[:3], objects)))

    def trick(self, name):
        """Have the stick figure do one of TRICKS, as soon as he can."""
        self._command(TRICK, arg=TRICKS[name])

    def maze(self, color="#3d8bff", size=2, holes=4):
        """Switch to the board's marble maze; size is 1 to 5, holes 0 to 12, and color is the marble's."""
        self._last = None
        self._command(MAZE, payload=bytes((*ImageColor.getrgb(color)[:3], size, holes)))

    def room(self, color="#4f7f78", tree=False):
        """Switch to the board's room behind the glass; color is the wallpaper's, tree swaps the plant for a Christmas tree."""
        self._last = None
        self._command(ROOM, payload=bytes((*ImageColor.getrgb(color)[:3], tree)))

    def iridescent(self, colors, detail=3, flow=4):
        """Switch to the board's iridescent film; colors are the six it goes round through, detail is 1 to 5, flow 0 to 10."""
        if len(colors) != 6:
            raise ValueError("a palette has six colours")
        self._last = None
        stops = [v for c in colors for v in ImageColor.getrgb(c)[:3]]
        self._command(IRIDESCENT, payload=bytes((*stops, detail, flow)))

    def world(self, pace=1, new=False):
        """Switch to the board's world, which goes on by itself; pace is 0 (a year a minute) to 3 (as fast as it can).

        new ends the one there is and begins another."""
        self._last = None
        self._command(WORLD, payload=bytes((pace, new)))

    def pet(self, color="#5adcbe"):
        """Switch to the board's pet, who is made of jelly."""
        self._last = None
        self._command(PET, payload=bytes(ImageColor.getrgb(color)[:3]))

    def chronicle(self, smaller=False):
        """What has happened in the world, as (year, how much it matters from 1 to 5, text), oldest first."""
        size = int(self._command(CHRONICLE, arg=int(smaller)))
        data = self._serial.read(size)
        if len(data) != size:
            raise DisplayError("incomplete chronicle")
        lines = [line.split("\t") for line in data.decode("ascii", "replace").splitlines()[1:]]
        return [(int(year), int(weight), text) for year, weight, text in lines]

    def marquee(self, strip):
        """Scroll an image across the display forever, which the board does by itself.

        The image is as high as the canvas, as wide as you like in steps of 64, and follows on itself."""
        if strip.height != self.size[1] or not strip.width or strip.width % BLOCK:
            raise ValueError(f"the image must be a multiple of {BLOCK} wide and {self.size[1]} high")
        pixels = rgb565(strip.rotate(self.rotation, expand=True)).astype(">u2")
        rows = self.rotation in (90, 270)
        count = strip.width // BLOCK
        blocks = [zlib.compress(b.tobytes()) for b in np.split(pixels, count, axis=0 if rows else 1)]
        ends = np.cumsum([len(b) for b in blocks]).astype("<u4").tobytes()
        payload = struct.pack("<BBH", rows, self.rotation in (90, 180), count) + ends + b"".join(blocks)
        if len(payload) > MAX_MESSAGE:
            raise TooLong("the message is too long at this size")
        self._last = None
        self._command(MARQUEE, payload=payload)

    def speed(self, pixels_per_second):
        """How fast the marquee moves."""
        self._command(SPEED, payload=struct.pack("<H", pixels_per_second))

    def save(self):
        """Have the board remember its own screens and the brightness, for when it has no computer."""
        self._command(SAVE, timeout=60)

    def snapshot(self):
        """What the board is drawing right now, at half size."""
        size = int(self._command(SNAPSHOT))
        data = self._serial.read(size)
        if len(data) != size:
            raise DisplayError("incomplete snapshot")
        p = np.frombuffer(data, ">u2").reshape(HEIGHT // 2, WIDTH // 2)
        rgb = np.dstack(((p >> 11) * 255 // 31, (p >> 5 & 63) * 255 // 63, (p & 31) * 255 // 31))
        return Image.fromarray(rgb.astype(np.uint8))

    def show(self, image):
        """Show a Pillow image, fitted to the screen. Only the changed area is sent."""
        image = image.convert("RGB")
        if image.size != self.size:
            image = ImageOps.pad(image, self.size, Image.LANCZOS)
        if self.rotation:
            image = image.rotate(self.rotation, expand=True)
        frame = rgb565(image).astype("<u2")

        x0, y0, x1, y1 = 0, 0, WIDTH, HEIGHT
        if self._last is not None:
            changed = frame != self._last
            if not changed.any():
                return
            rows, cols = np.flatnonzero(changed.any(1)), np.flatnonzero(changed.any(0))
            y0, y1, x0, x1 = int(rows[0]), int(rows[-1]) + 1, int(cols[0]), int(cols[-1]) + 1

        raw = frame[y0:y1, x0:x1].tobytes()
        packed = zlib.compress(raw, 1)
        cmd, payload = (ZLIB, packed) if len(packed) < len(raw) else (RAW, raw)
        self._last = None  # unknown until the board confirms
        self._command(cmd, rect=(x0, y0, x1 - x0, y1 - y0), payload=payload)
        self._last = frame

    def close(self):
        self._serial.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()


def font(size):
    for name in ("/System/Library/Fonts/SFNS.ttf", "/System/Library/Fonts/Helvetica.ttc", "DejaVuSans.ttf"):
        try:
            return ImageFont.truetype(name, size)
        except OSError:
            pass
    return ImageFont.load_default()


def centered(draw, y, text, size, fill="white"):
    draw.text((draw.im.size[0] / 2, y), text, font=font(size), fill=fill, anchor="mm")


def text_image(size, text):
    """Largest text that fits, centred."""
    image = Image.new("RGB", size)
    draw = ImageDraw.Draw(image)
    for points in range(120, 9, -2):
        f = font(points)
        box = draw.multiline_textbbox((0, 0), text, font=f, align="center")
        if box[2] - box[0] <= size[0] - 12 and box[3] - box[1] <= size[1] - 12:
            break
    x = (size[0] - box[0] - box[2]) / 2
    y = (size[1] - box[1] - box[3]) / 2
    draw.multiline_text((x, y), text, font=f, fill="white", align="center")
    return image


def test_image(size):
    """Border shows the offset is right; labels show colour order and orientation."""
    w, h = size
    image = Image.new("RGB", size)
    draw = ImageDraw.Draw(image)
    bars = ["red", "lime", "blue", "white"]
    for i, color in enumerate(bars):
        top, bottom = h * (i + 1) // 6, h * (i + 2) // 6
        draw.rectangle((0, top, w, bottom - 1), fill=color)
        name = {"lime": "GREEN"}.get(color, color.upper())
        centered(draw, (top + bottom) / 2, name, 22, "black" if color in ("lime", "white") else "white")
    centered(draw, h / 12, "TOP", 22)
    for x in range(w):
        v = x * 255 // (w - 1)
        draw.line((x, h * 5 // 6, x, h), fill=(v, v, v))
    draw.rectangle((0, 0, w - 1, h - 1), outline="yellow")
    return image


def clock_image(size):
    image = Image.new("RGB", size)
    draw = ImageDraw.Draw(image)
    mid = size[1] / 2
    centered(draw, mid - 24, time.strftime("%H:%M"), 58)
    centered(draw, mid + 20, time.strftime("%S"), 26, "#ff9f0a")
    centered(draw, mid + 52, time.strftime("%a %d %b"), 20, "#8e8e93")
    return image


def play(display, path, loop):
    with Image.open(path) as source:
        frames = [(ImageOps.exif_transpose(f).convert("RGB"), f.info.get("duration", 100) / 1000)
                  for f in ImageSequence.Iterator(source)]
    while True:
        for image, duration in frames:
            start = time.monotonic()
            display.show(image)
            if len(frames) > 1:
                time.sleep(max(0, duration - (time.monotonic() - start)))
        if len(frames) == 1 or not loop:
            return


def bench(display, seconds=5):
    rng = np.random.default_rng(0)
    noise = [Image.fromarray(rng.integers(0, 256, (display.size[1], display.size[0], 3), np.uint8)) for _ in range(4)]
    gradient = Image.linear_gradient("L").resize(display.size)
    scroll = [ImageOps.colorize(gradient.rotate(180 * (i % 2)), "navy", "orange") for i in range(4)]
    for name, frames in (("full-screen noise (worst case)", noise), ("full-screen gradient", scroll)):
        count, start = 0, time.monotonic()
        while time.monotonic() - start < seconds:
            display.show(frames[count % 4])
            count += 1
        print(f"{name}: {count / (time.monotonic() - start):.1f} fps")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--port", help="serial port (default: find it)")
    parser.add_argument("--rotate", type=int, default=0, choices=(0, 90, 180, 270))
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("info", help="check the connection")
    sub.add_parser("test", help="show a test pattern")
    sub.add_parser("clock", help="show a clock until Ctrl-C")
    sub.add_parser("bench", help="measure the frame rate")
    p = sub.add_parser("text", help="show text")
    p.add_argument("text")
    p = sub.add_parser("image", help="show an image or animated GIF")
    p.add_argument("path")
    p.add_argument("--once", action="store_true", help="play a GIF once instead of looping")
    p = sub.add_parser("marquee", help="scroll text; the display remembers this and its other own screens without a computer")
    p.add_argument("text")
    p.add_argument("--color", default="#ffb000")
    p.add_argument("--background", default="#000000")
    p.add_argument("--points", type=int, default=96)
    p.add_argument("--speed", type=int, default=90, choices=range(0, 301), metavar="0-300")
    p = sub.add_parser("liquid", help="show the liquid simulation")
    p.add_argument("--color", default="#1e90ff")
    p.add_argument("--level", type=int, default=40, choices=range(0, 71), metavar="0-70")
    p.add_argument("--boat", default="none", choices=BOATS)
    p = sub.add_parser("stickman", help="show a stick figure trying to stand up straight")
    p.add_argument("--color", default="#f4f1e8")
    p.add_argument("--objects", type=int, default=5, choices=range(0, 9), metavar="0-8")
    p = sub.add_parser("trick", help="have the stick figure do something now, while he is showing")
    p.add_argument("name", choices=TRICKS)
    p = sub.add_parser("maze", help="play a marble maze by tilting the display")
    p.add_argument("--color", default="#3d8bff")
    p.add_argument("--size", type=int, default=2, choices=range(1, 6), metavar="1-5")
    p.add_argument("--holes", type=int, default=4, choices=range(0, 13), metavar="0-12")
    p = sub.add_parser("room", help="look around in a room by tilting the display")
    p.add_argument("--color", default="#4f7f78", help="of the wallpaper")
    p.add_argument("--tree", action="store_true", help="a Christmas tree instead of the plant")
    p = sub.add_parser("iridescent", help="show an iridescent film that follows the tilt")
    p.add_argument("--palette", default="Soap bubble", choices=palettes(), metavar="NAME",
                   help="one of: " + ", ".join(palettes()))
    p.add_argument("--detail", type=int, default=3, choices=range(1, 6), metavar="1-5")
    p.add_argument("--flow", type=int, default=4, choices=range(0, 11), metavar="0-10")
    p = sub.add_parser("world", help="show a small world that makes its own history")
    p.add_argument("--pace", type=int, default=1, choices=range(0, 4), metavar="0-3",
                   help="a year every minute (0), 10 seconds (1) or 2 seconds (2), or as fast as it can (3)")
    p.add_argument("--new", action="store_true", help="end the world there is, for good, and begin another")
    p = sub.add_parser("pet", help="show a pet made of jelly, to stroke with the BOOT button")
    p.add_argument("--color", default="#5adcbe")
    p = sub.add_parser("chronicle", help="tell what has happened in that world")
    p.add_argument("--smaller", action="store_true", help="smaller events too")
    p = sub.add_parser("brightness", help="set the backlight, 0-100")
    p.add_argument("percent", type=int)
    args = parser.parse_args()

    try:
        with TinyDisplay(args.port, args.rotate) as d:
            if args.command == "info":
                print(d._serial.port, d.info())
            elif args.command == "test":
                d.show(test_image(d.size))
            elif args.command == "text":
                d.show(text_image(d.size, args.text.replace("\\n", "\n")))
            elif args.command == "image":
                play(d, args.path, not args.once)
            elif args.command == "marquee":
                from marquee import marquee_image
                d.speed(args.speed)
                d.marquee(marquee_image(args.text, d.size, args.points, args.color, args.background))
            elif args.command == "liquid":
                d.liquid(args.color, args.level, args.boat)
            elif args.command == "stickman":
                d.stickman(args.color, args.objects)
            elif args.command == "trick":
                d.trick(args.name)
            elif args.command == "maze":
                d.maze(args.color, args.size, args.holes)
            elif args.command == "room":
                d.room(args.color, args.tree)
            elif args.command == "iridescent":
                d.iridescent(palettes()[args.palette], args.detail, args.flow)
            elif args.command == "world":
                d.world(args.pace, args.new)
            elif args.command == "pet":
                d.pet(args.color)
            elif args.command == "chronicle":
                for year, _, text in d.chronicle(args.smaller):
                    print(f"{year:6}  {text}")
            elif args.command == "brightness":
                d.brightness(args.percent)
            elif args.command == "bench":
                bench(d)
            elif args.command == "clock":
                while True:
                    d.show(clock_image(d.size))
                    time.sleep(1 - time.time() % 1)
            if args.command in ("marquee", "liquid", "stickman", "maze", "room", "iridescent", "world", "pet", "brightness"):
                d.save()
    except KeyboardInterrupt:
        pass
    except (DisplayError, TooLong, OSError) as e:
        sys.exit(f"error: {e}")


if __name__ == "__main__":
    main()
