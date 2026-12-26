# tiny-display

Uses a Waveshare ESP32-S3-LCD-1.47B (172x320, ST7789) as a small USB display.
`firmware/` runs on the board and draws what it receives, or runs a simulation by itself; `tinydisplay.py` runs on the computer.

## App

A Mac app for editing what the display shows: a scrolling marquee, a liquid, a stick figure trying to stand up
straight, a marble maze, a room behind the glass, an iridescent film, a small world with a history of its own, a pet made of jelly, or a tree that grows on a hill. Plug the display in and change things; the app says when they are saved and it is safe to unplug.
The display runs all of this by itself, and comes back with it whenever it gets power, from a computer or a charger.

To change what it shows without a computer, press its BOOT button for the next screen or RESET for the one before. The
order is marquee, liquid, stick figure, maze, room, iridescent, world, pet, tree. Twisting the display over and back twice, quickly, as if turning a key, also
moves on to the next. The display remembers the choice, and the app follows it. While the pet is showing, BOOT is a hand
that strokes him, so leave him with a twist or RESET.

RESET restarts the display, so it takes a moment. Do not hold BOOT while pressing RESET or plugging in: the display then
stays dark, waiting for new firmware, until you press RESET again.

Below the picture, the app tells how warm it is inside the display's chip, which `tinydisplay.py info` does too.

### Updating the display

Both apps bring the display's firmware along, and while they are open they look for newer firmware at
https://smudded.github.io/tiny-display/. If the display has an older version, they offer to update it, which takes
under a minute with the display plugged in; it does not work over Bluetooth. The settings, the world and the tree stay,
though the last two go back to when they were last saved. Below the settings, the same firmware can be installed again.
Without internet, the apps use the firmware that they brought along.

An update that was interrupted can leave the display dark. Plug it in and the app offers to install the firmware again. If the
app does not get through to it, hold BOOT while plugging it in, and try once more.

### Publishing firmware

After changing the firmware, raise `VERSION` in `firmware/src/version.h`, as the apps only offer a higher number as an update. If
it needs something from the app that older apps lack, also raise `APP` in `app/update.js` and set `NEEDS` to the same. Commit,
push to `main`, and then:

```sh
cd app
npm run publish:firmware
```

This builds and signs the firmware, puts it on the `gh-pages` branch, which GitHub Pages serves, and tags the commit it was made
from, such as `firmware-v4`. The apps only take firmware with the right signature, so nobody else can publish any, not even with
access to the GitHub account. It is `firmware/tools/publish.js`, and `app/update.js` is the other end.

The private key for signing is in the Keychain of the Mac that publishes, and macOS asks each time it is used. Without it, no
update can reach the apps that are out there, so keep a copy in a password manager. The first command shows it, and the second
one asks for it, to put it on another Mac:

```sh
security find-generic-password -a tiny-display -s "Tiny Display firmware key" -w
security add-generic-password -a tiny-display -s "Tiny Display firmware key" -T "" -w
```

The public half is in `app/key.js`. To publish from a fork, change the address in `app/update.js` and `app/index.html`, remove
`app/key.js` and run `npm run firmware:key`.

Packaging the apps also builds the firmware, to bring along; `npm run firmware` only does that part. All of this needs PlatformIO,
see [Setup on another machine](#setup-on-another-machine). `app/flash.js` puts the firmware on the display.

### Bluetooth

The display can also get its power from elsewhere, and the app then reaches it over Bluetooth: switch on "Use Bluetooth when
the display is not plugged in here". The first time, the display shows a code of six digits for you to type, so nobody can
take it over without seeing it. After that the computer or phone connects by itself. USB goes first if both are possible.

It talks with one at a time, so close the app on one device to use it on another. Pictures, updating and the commands below only work over USB,
and the preview in the app is slower over Bluetooth. If pairing goes wrong, for example after erasing the display, forget "Tiny Display" in the
Bluetooth settings of the computer or phone and connect again. macOS asks whether the app may use Bluetooth, and asks again
for every new build, as it is not signed by a known developer. The other end of the connection is `firmware/src/ble.h`.

The liquid can have a boat in it: a row boat, a sail boat, a cruise ship or a yellow submarine. It rides the waves,
capsizes when you overdo it, and rights itself again. Without a choice there is none.

In the maze, hold the display flat, like a tray, and tilt it to roll the marble to the green target. Holes send it back to
the start, and are only ever in dead ends. Every maze is new.

The stick figure lives in a house: a living room, a dining room, a kitchen and a bedroom beside each other, which the view
follows him through. There he reads in bed by the lamp, takes naps, watches television, puts his feet up in the recliner,
dusts and sweeps, and cooks with what is in the refrigerator, which he then eats at the table. He reacts to what is on
television, and what he has in his hands falls out of them when he does. The sun and the moon pass by the windows. The floor is always the
side of the display that is down. Tilt it and he falls out of bed. The house is in `firmware/src/stickman_house.h`.

Every few chores he goes out for a minute, where the flying objects are. There he walks about, chews gum, or takes out a toy: a magic wand, soap bubbles, a soccer ball or a
paddle ball. The wand knows nine spells: fireworks, a rainbow, butterflies, a shock wave, new
colours for the objects or for himself, a hat, and lifting an object or turning it into another.
A small dog likes to steal the soccer ball. After a chase it brings the ball back, or keeps it.

The buttons under "Stick figure" in the app have him do any of it as soon as he can: he may have to get back on his feet, or
walk to another room first. They can also throw something at him or trip him. For soccer, the dog and a walk, one side of the display has to be level.

The room is seen from wherever you are: tilt the display to look around in it, and knock on it to switch the lamp. Left
alone, the view wanders, and the lamp goes out and on again by itself. There are things to find; `firmware/src/room.h`
begins with a list of them, if you would rather know. Its light is worked out beforehand. After changing
`firmware/src/room_scene.h` or `firmware/tools/bake_room.cpp`, do that again:

```sh
cd firmware
c++ -std=c++17 -O3 tools/bake_room.cpp -o /tmp/bake_room -lpthread && /tmp/bake_room src/room.bin
```

The world makes its own history, also while another screen is showing: peoples settle, trade, fight and fall, and the land
changes under them. Tilt the display to turn its wind, or shake it for an earthquake. The app sets its pace, tells its
chronicle and can begin a new one. It is saved every 5 minutes, or every 10 while another screen is showing, so losing
power or pressing RESET takes it back by up to that much. Without power, time stands still in it. The rules are in
`firmware/src/world.h`. To try them out on a computer:

```sh
cd firmware
c++ -std=c++17 -O3 tools/world_lab.cpp -o /tmp/world_lab -lpthread -lz
/tmp/world_lab survey 200 20000                    # how different many worlds become
/tmp/world_lab story 187 3000                      # the chronicle of one
/tmp/world_lab film worlds.html 6000 187 "A name"  # a page to watch it on
```

The iridescent film changes colour with the angle you hold it at, and swirls when you shake it. Flip through its palettes in
the app. They are in `app/palettes.js`, six colours each; to add one, only the app has to be packaged again.

The pet is called Blot. Press BOOT to stroke him, or hold it to squeeze him. Knock on the display and he comes to the glass;
knock a rhythm and he knocks it back. Shaking makes him dizzy. He is in `firmware/src/pet.h`. To try him in a browser, make
a page of him, which needs clang and lld:

```sh
firmware/tools/preview_pet.sh /tmp/pet.html
```

The tree grows from a seedling, in years of 16 days, and what becomes of it depends on the weather, the seasons, the soil
and the animals. Tilt the display for wind, shake it for a gust, and knock on it to scare the animals and bring down snow and
acorns. It is in `firmware/src/tree.h`, and there is a page to watch it on, where the years can fly past:

```sh
firmware/tools/preview_tree.sh /tmp/tree.html
```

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
.venv/bin/python tinydisplay.py liquid --boat submarine   # or row, sail, cruise
.venv/bin/python tinydisplay.py stickman --objects 8
.venv/bin/python tinydisplay.py trick fireworks
.venv/bin/python tinydisplay.py maze --size 3 --holes 6
.venv/bin/python tinydisplay.py room --color "#7a4b5a" --tree
.venv/bin/python tinydisplay.py iridescent --palette Aurora --detail 4
.venv/bin/python tinydisplay.py world --pace 1        # --new ends the one there is and begins another
.venv/bin/python tinydisplay.py chronicle
.venv/bin/python tinydisplay.py pet --color "#5adcbe"
.venv/bin/python tinydisplay.py brightness 50
```

The display remembers its own screens and the brightness. The test pattern, text, images and clock need the computer, and are
gone when the power is.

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

## Licence

MIT, see [LICENSE](LICENSE). What else is in the compiled firmware is in [firmware/NOTICES.md](firmware/NOTICES.md).
