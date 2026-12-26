// Talks to the display over USB or Bluetooth. The protocol is described in firmware/src/main.cpp.

import { bluetoothPort, forgetBluetooth } from "./bluetooth.js";

export const USB_ID = { usbVendorId: 0x303a, usbProductId: 0x1001 }; // Espressif USB serial/JTAG
export const BLOCK = 64, MAX_MESSAGE = 3_000_000; // as in firmware/src/marquee.h
const INFO = 0, BACKLIGHT = 3, LIQUID = 4, SNAPSHOT = 5, STICKMAN = 6, MARQUEE = 7, SPEED = 8, SAVE = 9, SHOW = 10, MAZE = 11, ROOM = 12, IRIDESCENT = 13, WORLD = 14, CHRONICLE = 15, TRICK = 16, PET = 17, BOAT = 18, TREE = 19;
const KEEP = 1; // passes on what a screen looks like without showing it
const SCREENS = { liquid: 1, stickman: 2, marquee: 3, maze: 4, room: 5, iridescent: 6, world: 7, pet: 8, tree: 9 };
// What the stick figure can be asked to do, as in firmware/src/stickman.h
const TRICKS = {
  walk: 1, stretch: 2, fist: 3, gum: 4, bubbles: 5, soccer: 6, paddle: 7, dog: 8, throw: 9, trip: 10,
  lift: 16, turn: 17, paint: 18, hat: 19, fireworks: 20, rainbow: 21, butterflies: 22, nova: 23, glow: 24,
  read: 25, tv: 26, cook: 27, nap: 28, clean: 29, relax: 30, eat: 31, out: 32,
};
const NEWLINE = 10;

const crcTable = Uint32Array.from({ length: 256 }, (_, n) => {
  for (let k = 0; k < 8; k++) n = n & 1 ? 0xedb88320 ^ (n >>> 1) : n >>> 1;
  return n;
});

function crc32(bytes) {
  let c = 0xffffffff;
  for (const b of bytes) c = crcTable[(c ^ b) & 255] ^ (c >>> 8);
  return ~c >>> 0;
}

const rgb = (color) => [1, 3, 5].map((i) => parseInt(color.slice(i, i + 2), 16));

// The firmware does not know a command.
export class TooOld extends Error {}

// Something is plugged in that does not answer: a display without working firmware, or another board.
export class Silent extends Error {}

export class Display {
  #port; #reader; #writer; #pump;
  #received = new Uint8Array(0);
  #arrived = () => {};
  #failure = null;

  wireless = false;
  temperature = null; // inside its chip, in degrees Celsius; older firmware does not tell

  static async #ports() {
    return (await navigator.serial.getPorts()).filter((p) => {
      const { usbVendorId, usbProductId } = p.getInfo();
      return usbVendorId === USB_ID.usbVendorId && usbProductId === USB_ID.usbProductId;
    });
  }

  // The port of the only display that is plugged in, or null.
  static async onlyPort() {
    const ports = await Display.#ports();
    if (ports.length > 1) throw new Error("several devices are plugged in; leave only the display");
    return ports[0] ?? null;
  }

  static pluggedIn = async () => (await Display.#ports()).length > 0;

  // Connect over Bluetooth. Returns null if there is no display near.
  static async findNear(onPairing) {
    for (let again = true; ; again = false) {
      const port = await bluetoothPort(onPairing);
      if (!port) return null;
      const display = new Display();
      display.wireless = true;
      try {
        await display.#open(port, { onPairing: () => { again = false; onPairing(); } });
        return display;
      } catch (e) {
        await display.close();
        await port.close().catch(() => {});
        forgetBluetooth();
        if (!again) throw e; // or else it may only have been restarted or away, so look for it once more
      }
    }
  }

  // Connect to the first display that answers. Returns null if none is plugged in.
  static async find() {
    const ports = await Display.#ports();
    let failure;
    for (const port of ports) {
      const display = new Display();
      try {
        await display.#open(port);
        return display;
      } catch (e) {
        failure = e;
        await display.close();
      }
    }
    if (failure) throw failure;
    return null;
  }

  async #open(port, options = { baudRate: 115200, bufferSize: 65536 }) {
    try {
      await port.open(options);
    } catch (e) {
      throw new Error(this.wireless ? `Bluetooth did not connect (${e.message})` : "it is in use by another program");
    }
    this.#port = port;
    this.#reader = port.readable.getReader();
    this.#writer = port.writable.getWriter();
    this.#pump = this.#receive();
    // The board may be starting up, so keep asking and ignore what it says meanwhile.
    for (let attempt = 0; ; attempt++) {
      try {
        await this.info(this.wireless ? 2000 : 500);
        return;
      } catch (e) {
        if (this.#failure || attempt === 9) throw new Silent("it does not answer; is this the right device?");
      }
    }
  }

  async #receive() {
    try {
      for (;;) {
        const { value, done } = await this.#reader.read();
        if (done) break;
        const all = new Uint8Array(this.#received.length + value.length);
        all.set(this.#received);
        all.set(value, this.#received.length);
        this.#received = all;
        this.#arrived();
      }
    } catch { /* unplugged */ }
    this.#failure ??= new Error("it was unplugged");
    this.#arrived();
  }

  // Wait until size() finds that many bytes at the start of what was received, and take them.
  async #take(size, deadline) {
    for (;;) {
      const n = size(this.#received);
      if (n > 0) {
        const taken = this.#received.slice(0, n);
        this.#received = this.#received.slice(n);
        return taken;
      }
      if (this.#failure) throw this.#failure;
      const left = deadline - performance.now();
      if (left <= 0) throw new Error("it stopped answering");
      await new Promise((done) => {
        const timer = setTimeout(done, left);
        this.#arrived = () => { clearTimeout(timer); done(); };
      });
    }
  }

  async #command(cmd, { arg = 0, payload = new Uint8Array(0), timeout = 2000 } = {}) {
    if (this.#failure) throw this.#failure;
    const packet = new Uint8Array(22 + payload.length), view = new DataView(packet.buffer);
    packet.set([0x54, 0x44, 0x53, 0x50, cmd, arg]); // "TDSP"
    view.setUint32(14, payload.length, true);
    view.setUint32(18, crc32(payload), true);
    packet.set(payload, 22);
    if (this.wireless) timeout += 4000;
    const deadline = performance.now() + timeout + payload.length / (this.wireless ? 2 : 100);
    // A write waits forever if the board does not listen, so do not wait for it alone.
    this.#writer.write(packet).catch(() => {});
    for (;;) {
      const line = new TextDecoder().decode(await this.#take((r) => r.indexOf(NEWLINE) + 1, deadline)).trim();
      if (line.startsWith("TDSP OK")) return line.slice(7).trim();
      if (line.startsWith("TDSP ERR")) {
        if (line.slice(9) === "command") throw new TooOld();
        throw new Error(`it reported: ${line.slice(9)}`);
      }
    }
  }

  // The version of its firmware, or 0 if that is from before it had one.
  async version() { return Number((await this.info()).match(/version=(\d+)/)?.[1] ?? 0); }

  async info(timeout) {
    const answer = await this.#command(INFO, { timeout }), temperature = answer.match(/ temperature=(-?[\d.]+)/)?.[1];
    this.temperature = temperature === undefined ? null : Number(temperature);
    return answer;
  }

  brightness(percent) { return this.#command(BACKLIGHT, { arg: Math.round(percent * 2.55) }); }
  liquid(color, level) { return this.#command(LIQUID, { arg: KEEP, payload: Uint8Array.of(...rgb(color), level) }); }
  boat(kind) { return this.#command(BOAT, { arg: KEEP, payload: Uint8Array.of(kind) }); } // see firmware/src/boat.h
  stickman(color, objects) { return this.#command(STICKMAN, { arg: KEEP, payload: Uint8Array.of(...rgb(color), objects) }); }
  trick(name) { return this.#command(TRICK, { arg: TRICKS[name] }); }
  maze(color, size, holes) { return this.#command(MAZE, { arg: KEEP, payload: Uint8Array.of(...rgb(color), size, holes) }); }
  room(wallpaper, tree) { return this.#command(ROOM, { arg: KEEP, payload: Uint8Array.of(...rgb(wallpaper), tree) }); }
  iridescent(colors, detail, flow) {
    return this.#command(IRIDESCENT, { arg: KEEP, payload: Uint8Array.of(...colors.flatMap(rgb), detail, flow) });
  }
  pet(color) { return this.#command(PET, { arg: KEEP, payload: Uint8Array.of(...rgb(color)) }); }
  // pace: 0 is a year a minute, 3 is as fast as it can.
  world(pace) { return this.#command(WORLD, { arg: KEEP, payload: Uint8Array.of(pace, 0) }); }
  newWorld(pace) { return this.#command(WORLD, { arg: KEEP, payload: Uint8Array.of(pace, 1) }); }

  // pace: a day in 2 minutes (0), 4 minutes (1) or 15 seconds (2). The last byte leaves the weather alone.
  tree(pace) { return this.#command(TREE, { arg: KEEP, payload: Uint8Array.of(pace, 0, 255) }); }
  newTree(pace) { return this.#command(TREE, { arg: KEEP, payload: Uint8Array.of(pace, 1, 255) }); }

  // How the world is doing, and what has happened there, oldest first.
  async chronicle(all) {
    const size = Number(await this.#command(CHRONICLE, { arg: all ? 1 : 0 }));
    const data = await this.#take((r) => (r.length >= size ? size : 0), performance.now() + (this.wireless ? 15000 : 2000));
    const [now, ...events] = new TextDecoder().decode(data).trimEnd().split("\n").map((line) => line.split("\t"));
    const [year, people, nations, age] = now.map(Number);
    return {
      year, people: people * 100, nations, age, largest: now[4],
      events: events.map(([when, weight, text]) => ({ year: Number(when), weight: Number(weight), text })),
    };
  }

  speed(pixelsPerSecond) { return this.#command(SPEED, { payload: Uint8Array.of(pixelsPerSecond & 255, pixelsPerSecond >> 8) }); }
  marquee(message) { return this.#command(MARQUEE, { arg: KEEP, payload: message }); }
  show(screen) { return this.#command(SHOW, { arg: SCREENS[screen] }); }

  // The screen it is showing, or null if it shows a picture from another program. The buttons on the display change it.
  async showing() {
    const screen = (await this.info()).match(/showing=(\w+)/)?.[1];
    return screen in SCREENS ? screen : null;
  }

  // Have the display remember its setup for when it has no computer.
  save() { return this.#command(SAVE, { timeout: 60000 }); }

  // What the display is drawing right now, at half size, the way its screen is built (portrait).
  async snapshot() {
    const size = Number(await this.#command(SNAPSHOT));
    const data = await this.#take((r) => (r.length >= size ? size : 0), performance.now() + (this.wireless ? 15000 : 2000));
    const image = new ImageData(86, 160), p = image.data;
    for (let i = 0; i < size / 2; i++) {
      const v = data[2 * i] << 8 | data[2 * i + 1];
      p[4 * i] = (v >> 11) * 255 / 31;
      p[4 * i + 1] = (v >> 5 & 63) * 255 / 63;
      p[4 * i + 2] = (v & 31) * 255 / 31;
      p[4 * i + 3] = 255;
    }
    return image;
  }

  async close() {
    this.#failure ??= new Error("closed");
    try { await this.#reader?.cancel(); } catch { /* already gone */ }
    await this.#pump;
    try { this.#reader?.releaseLock(); } catch { /* already gone */ }
    try { await this.#writer?.abort(); } catch { /* already gone */ }
    try { this.#writer?.releaseLock(); } catch { /* already gone */ }
    try { await this.#port?.close(); } catch { /* already gone */ }
  }
}
