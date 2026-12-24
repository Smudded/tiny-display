// The display over Bluetooth, as something that display.js can use like a serial port. The other end is
// firmware/src/ble.h. Android's web view has no Bluetooth, so there the app itself has this (see its preload.js).

const uuid = (n) => `7d1a000${n}-5c3b-4e8f-9a62-1b4f0c7e5d20`;
const SERVICE = uuid(1), IN = uuid(2), OUT = uuid(3);
const PAIR_WITHIN = 90000; // ms, as in ble.h
const sleep = (ms) => new Promise((done) => setTimeout(done, ms));

let device = null; // the one that was used last

// Looking for one is only allowed as if the user had just clicked on something, so main.js calls this.
window.chooseBluetooth = async () => {
  try {
    device = await navigator.bluetooth.requestDevice({ filters: [{ services: [SERVICE] }] });
  } catch (e) {
    device = null;
    if (e.name !== "NotFoundError") throw e;
    if (!(await navigator.bluetooth.getAvailability()))
      throw new Error("Bluetooth is off, or not allowed for Tiny Display in System Settings › Privacy & Security");
  }
};

const portOf = (device) => {
  let input = null, closed = false;
  const lost = () => {
    try { input?.error(new Error("closed")); } catch { /* it was closed here */ }
    input = null;
  };

  const port = {
    slow: true,

    // onPairing is called if the display shows a code that has to be typed first.
    async open({ onPairing }) {
      const { gatt } = device;
      device.addEventListener("gattserverdisconnected", lost);
      const service = await (await gatt.connect()).getPrimaryService(SERVICE);
      const into = await service.getCharacteristic(IN), from = await service.getCharacteristic(OUT);

      // Reading is refused until this computer is paired, for which the system asks by itself.
      const asking = setTimeout(onPairing, 1500), until = performance.now() + PAIR_WITHIN;
      try {
        for (;;) {
          try {
            await into.readValue();
            break;
          } catch (e) {
            if (!gatt.connected || closed || performance.now() > until) throw e;
            await sleep(1000);
          }
        }
      } finally {
        clearTimeout(asking);
      }
      from.addEventListener("characteristicvaluechanged", ({ target: { value } }) =>
        input?.enqueue(new Uint8Array(value.buffer.slice(value.byteOffset, value.byteOffset + value.byteLength))));
      await from.startNotifications();
      const piece = (await into.readValue()).getUint16(0, true); // how much fits into one write

      port.readable = new ReadableStream({
        start(controller) { input = controller; },
        cancel() { input = null; },
      });
      port.writable = new WritableStream({
        async write(bytes, { signal }) {
          for (let at = 0; at < bytes.length && !signal.aborted; at += piece)
            await into.writeValueWithResponse(bytes.slice(at, at + piece));
        },
      });
    },

    async close() {
      closed = true;
      device.removeEventListener("gattserverdisconnected", lost);
      device.gatt.disconnect();
    },
  };
  return port;
};

// Returns a port, or null if there is no display near. Android already pairs here, and so needs onPairing.
export const bluetoothPort = window.bluetoothPort ?? (async () => {
  if (!device) await window.app.chooseBluetooth();
  return device && portOf(device);
});

// To look for it again, as it cannot be reached.
export function forgetBluetooth() {
  device = null;
}
