# tiny-display

Uses a Waveshare ESP32-S3-LCD-1.47B (172x320, ST7789) as a small USB display.
`firmware/` runs on the board and draws what it receives, or a liquid simulation; `tinydisplay.py` runs on the computer.

## Web page

```sh
.venv/bin/python web.py    # then open http://localhost:8765
```

Switches between a scrolling marquee and a liquid that follows how you tilt the board, with a live preview.
The marquee runs only while `web.py` does. The liquid runs on the board, which also starts with it when powered up.
Settings are kept in `settings.json`. The page is reachable only from this computer.
`web.py` holds the display while it runs, so stop it before using the commands below.

## Command line

```sh
.venv/bin/python tinydisplay.py test                    # test pattern
.venv/bin/python tinydisplay.py --rotate 90 text "hello"
.venv/bin/python tinydisplay.py image photo.jpg         # also animated GIFs
.venv/bin/python tinydisplay.py clock
.venv/bin/python tinydisplay.py liquid --color "#ff5a1f" --level 50
.venv/bin/python tinydisplay.py brightness 50
```

From Python:

```python
from tinydisplay import TinyDisplay
with TinyDisplay(rotation=90) as d:
    d.show(image)   # any Pillow image; d.size is the canvas size
```

## Setup on another machine

```sh
python3 -m venv .venv
.venv/bin/pip install -r requirements.txt platformio
.venv/bin/pio run -d firmware -t upload
```

## Restore the factory firmware

```sh
.venv/bin/pio pkg exec -p tool-esptoolpy -- esptool.py --chip esp32s3 write_flash 0 "$PWD/backup/factory-flash-16MB.bin"
```
