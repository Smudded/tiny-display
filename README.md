# tiny-display

Uses a Waveshare ESP32-S3-LCD-1.47B (172x320, ST7789) as a small USB display.
`firmware/` runs on the board and draws what it receives, or runs a simulation by itself; `tinydisplay.py` runs on the computer.

## App

A Mac app for editing what the display shows: a scrolling marquee, a liquid, a stick figure trying to stand up
straight, a marble maze, a room behind the glass, or an iridescent film. Plug the display in and change things; the app says when they are saved and it is safe to unplug.
The display runs all of this by itself, and comes back with it whenever it gets power, from a computer or a charger.

To change what it shows without a computer, press its BOOT button for the next screen or RESET for the one before. The
order is marquee, liquid, stick figure, maze, room, iridescent. Twisting the display over and back twice, quickly, as if turning a key, also
moves on to the next. The display remembers the choice, and the app follows it.

RESET restarts the display, so it takes a moment. Do not hold BOOT while pressing RESET or plugging in: the display then
stays dark, waiting for new firmware, until you press RESET again.

In the maze, hold the display flat, like a tray, and tilt it to roll the marble to the green target. Holes send it back to
the start, and are only ever in dead ends. Every maze is new.

The room is seen from wherever you are: tilt the display to look around in it, and knock on it to switch the lamp. Left
alone, the view wanders, and the lamp goes out and on again by itself. There are things to find; `firmware/src/room.h`
begins with a list of them, if you would rather know. Its light is worked out beforehand. After changing
`firmware/src/room_scene.h` or `firmware/tools/bake_room.cpp`, do that again:

```sh
cd firmware
c++ -std=c++17 -O3 tools/bake_room.cpp -o /tmp/bake_room -lpthread && /tmp/bake_room src/room.bin
```

The iridescent film changes colour with the angle you hold it at, and swirls when you shake it. Flip through its palettes in
the app. They are in `app/palettes.js`, six colours each; to add one, only the app has to be packaged again.

```sh
cd app
npm install && npx install-electron
npm start            # try it
npm run package      # makes "app/dist/Tiny Display-darwin-arm64/Tiny Display.app"; move it to Applications
```

With "Open this window when the display is plugged in" switched on, the app starts at login and waits in the menu bar.
It keeps its settings in `~/Library/Application Support/Tiny Display`, and passes them on to the display whenever it
connects. While its window is open it holds the display, so close it before using the commands below or flashing.

## Android app

The same app for a phone or tablet with Android 9 or later that can power USB devices, as most with USB-C can. `android/`
wraps the page from `app/`, so a change to the page goes into both apps; the USB port is in `SerialPort.java`.

It takes Android Studio, or a JDK 17 in `JAVA_HOME`, and the Android SDK with platform 34, in `~/Library/Android/sdk` or `ANDROID_HOME`:

```sh
cd app
npm run package:android   # makes "app/dist/Tiny Display.apk"
~/Library/Android/sdk/platform-tools/adb install -r "dist/Tiny Display.apk"
```

Or copy the file to the phone and open it there. It is signed with the key in `~/.android/debug.keystore`. Android only
updates an app that was signed with the same key, so on another computer, uninstall the old one first.

Android asks before the app may use the display, each time it is plugged in or RESET is pressed. To be asked only once, switch
on "Open this app when the display is plugged in", plug the display in again, and tick "Always open". The app lets go of the
display when you leave it, after saving the last changes. It has its own settings, so whichever app connects last decides
what the display shows, except for which screen, which both take from the display.

## Command line

```sh
.venv/bin/python tinydisplay.py test                    # test pattern
.venv/bin/python tinydisplay.py --rotate 90 text "hello"
.venv/bin/python tinydisplay.py image photo.jpg         # also animated GIFs
.venv/bin/python tinydisplay.py clock
.venv/bin/python tinydisplay.py --rotate 90 marquee "hello" --speed 120
.venv/bin/python tinydisplay.py liquid --color "#ff5a1f" --level 50
.venv/bin/python tinydisplay.py stickman --objects 8
.venv/bin/python tinydisplay.py maze --size 3 --holes 6
.venv/bin/python tinydisplay.py room --color "#7a4b5a" --tree
.venv/bin/python tinydisplay.py iridescent --palette Aurora --detail 4
.venv/bin/python tinydisplay.py brightness 50
```

The last seven are saved on the display. The others need the computer, and are gone when the power is.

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
