// Puts firmware on the display over USB, by talking to the loader that is in the chip's ROM. As that cannot be
// overwritten, this also works after an update was interrupted. The protocol is described at
// https://docs.espressif.com/projects/esptool/en/latest/esp32s3/advanced-topics/serial-protocol.html

const WRITE_REG = 0x09, READ_REG = 0x0a, SYNC = 0x08, SET_FLASH = 0x0b, ATTACH_FLASH = 0x0d;
const BEGIN = 0x10, DATA = 0x11, MD5 = 0x13, WHICH_CHIP = 0x14;
const ESP32_S3 = 9;
const FLASH_SIZE = 16 << 20;
const BLOCK = 1024; // the most that the loader takes at once
const END = 0xc0, ESCAPE = 0xdb; // around and inside packets
const sleep = (ms) => new Promise((done) => setTimeout(done, ms));

const words = (...values) => new Uint8Array(Uint32Array.from(values).buffer); // little-endian, as everything it runs on
const unpack64 = (text) => Uint8Array.from(atob(text), (c) => c.charCodeAt(0));

class Loader {
  #port; #reader; #writer; #pump;
  #partial = null; // the packet that is coming in
  #packets = [];
  #arrived = () => {};
  #failure = null;

  async open(port) {
    await port.open({ baudRate: 115200, bufferSize: 65536 });
    this.#port = port;
    this.#reader = port.readable.getReader();
    this.#writer = port.writable.getWriter();
    this.#pump = this.#receive();
  }

  async #receive() {
    try {
      for (let escaped = false; ;) {
        const { value, done } = await this.#reader.read();
        if (done) break;
        for (const byte of value) {
          if (byte === END) {
            if (this.#partial?.length) {
              this.#packets.push(Uint8Array.from(this.#partial));
              this.#partial = null;
            } else {
              this.#partial = [];
            }
            escaped = false;
          } else if (!this.#partial) {
            // what the board says while it starts
          } else if (escaped) {
            this.#partial.push(byte === 0xdc ? END : ESCAPE);
            escaped = false;
          } else if (byte === ESCAPE) {
            escaped = true;
          } else {
            this.#partial.push(byte);
          }
        }
        this.#arrived();
      }
    } catch { /* unplugged */ }
    this.#failure ??= new Error("it was unplugged");
    this.#arrived();
  }

  // Returns the value and the first `size` bytes of data in the answer.
  async #command(op, data, { size = 0, checksum = 0, timeout = 3000 } = {}) {
    if (this.#failure) throw this.#failure;
    const packet = new Uint8Array(8 + data.length), view = new DataView(packet.buffer);
    packet.set([0, op]);
    view.setUint16(2, data.length, true);
    view.setUint32(4, checksum, true);
    packet.set(data, 8);
    const framed = [END];
    for (const byte of packet) {
      if (byte === END) framed.push(ESCAPE, 0xdc);
      else if (byte === ESCAPE) framed.push(ESCAPE, 0xdd);
      else framed.push(byte);
    }
    framed.push(END);
    const deadline = performance.now() + timeout;
    this.#packets = [];
    this.#writer.write(Uint8Array.from(framed)).catch(() => {}); // waits forever if nobody listens
    for (;;) {
      while (this.#packets.length) {
        const answer = this.#packets.shift();
        if (answer[0] !== 1 || answer[1] !== op || answer.length < 10) continue;
        const status = answer.length >= 10 + size ? 8 + size : 8;
        if (answer[status] || status !== 8 + size) throw new Error(`its loader reported error ${answer[status + 1]}`);
        return { value: new DataView(answer.buffer).getUint32(4, true), data: answer.slice(8, 8 + size) };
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

  // One line at a time, as passing through a wrong combination of the two does something else.
  async #lines(...steps) {
    for (const step of steps) {
      if (typeof step === "number") await sleep(step);
      else await this.#port.setSignals(step);
    }
  }

  // Restart the board into its loader.
  async start() {
    const dtr = (on) => ({ dataTerminalReady: on }), rts = (on) => ({ requestToSend: on });
    await this.#lines(rts(false), dtr(false), 100, dtr(true), rts(false), 100, rts(true), dtr(false), rts(true), 100, dtr(false), rts(false));
    for (let attempt = 0; ; attempt++) {
      try {
        await this.#command(SYNC, Uint8Array.of(7, 7, 0x12, 0x20, ...Array(32).fill(0x55)), { timeout: 200 });
        break;
      } catch (e) {
        if (this.#failure || attempt === 9) throw e;
      }
    }
    await sleep(100); // it answers that eight times
  }

  async chip() {
    const { data } = await this.#command(WHICH_CHIP, new Uint8Array(0), { size: 20 });
    return new DataView(data.buffer).getUint32(12, true);
  }

  #register(address, value, mask = 0xffffffff) { return this.#command(WRITE_REG, words(address, value, mask, 0)); }

  async prepare() {
    // Over this kind of USB the watchdogs stay on, and would restart the board halfway.
    await this.#register(0x600080b0, 0x50d83aa1);
    await this.#register(0x60008098, 0);
    await this.#register(0x600080b0, 0);
    await this.#register(0x600080b8, 0x8f1d312a);
    const { value } = await this.#command(READ_REG, words(0x600080b4));
    await this.#register(0x600080b4, value | 1 << 31);
    await this.#register(0x600080b8, 0);
    await this.#command(ATTACH_FLASH, words(0, 0));
    await this.#command(SET_FLASH, words(0, FLASH_SIZE, 0x10000, 0x1000, 256, 0xffff));
  }

  async has({ at, size, md5 }) {
    const { data } = await this.#command(MD5, words(at, size, 0, 0), { size: 32, timeout: 10000 });
    return new TextDecoder().decode(data) === md5;
  }

  async write({ at, size, packed }, progress) {
    const all = unpack64(packed), blocks = Math.ceil(all.length / BLOCK);
    await this.#command(BEGIN, words(size, blocks, BLOCK, at, 0), { timeout: 15000 }); // this erases it first
    for (let i = 0; i < blocks; i++) {
      const block = all.subarray(i * BLOCK, (i + 1) * BLOCK), data = new Uint8Array(16 + block.length);
      data.set(words(block.length, i, 0, 0));
      data.set(block, 16);
      await this.#command(DATA, data, { checksum: block.reduce((sum, byte) => sum ^ byte, 0xef), timeout: 10000 });
      progress((i + 1) / blocks);
    }
  }

  // Restart the board into its firmware.
  async leave(known) {
    if (known) await this.#register(0x6000812c, 0, 1); // or it might come back in the loader
    await this.#lines({ requestToSend: true }, 100, { requestToSend: false }, 2000); // which takes a moment to start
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

// getPort finds the port to use, or null if it is not there. Restarting can make it go away for a moment.
async function connect(getPort) {
  for (let attempt = 0; ; attempt++) {
    const loader = new Loader();
    try {
      const port = await getPort();
      if (!port) throw new Error("it was unplugged");
      await loader.open(port);
      await loader.start();
      return loader;
    } catch (e) {
      await loader.close();
      if (attempt === 9) throw new Error(`its loader did not start (${e.message})`);
      await sleep(1000);
    }
  }
}

// Calls progress with how much is done, from 0 to 1. What else the display has saved stays as it is.
export async function flash(getPort, { pieces }, progress) {
  const loader = await connect(getPort);
  const total = pieces.reduce((sum, { size }) => sum + size, 0);
  let done = 0, known = false;
  let whole = true; // whether what is on it can still start
  try {
    known = await loader.chip() === ESP32_S3;
    if (!known) throw new Error("this is another kind of device");
    await loader.prepare();
    for (const piece of pieces) {
      for (let tries = 0; !(await loader.has(piece)); tries++) {
        if (tries === 3) throw new Error("the firmware did not arrive in one piece");
        whole = false;
        await loader.write(piece, (part) => progress((done + part * piece.size) / total));
      }
      done += piece.size;
      progress(done / total);
    }
    whole = true;
  } finally {
    if (whole) await loader.leave(known).catch(() => {});
    await loader.close();
  }
}
