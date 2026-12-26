// Runs before the page, and gives it what a web view lacks: the functions of the Mac app's
// preload.js, and as much of navigator.serial as display.js uses. MainActivity.java does the work.
//
// All messages are JSON: a call { id, method, value } gets one answer { id, value } or { id, error },
// and an { event, value } comes by itself. Bytes are in base64, as older web views only pass on text.
(() => {
  document.documentElement.className = "android";
  const { native } = window;
  const waiting = new Map();
  let calls = 0;
  let input = null; // from the display that is open
  let onPairing = () => {};

  const call = (method, value) => new Promise((resolve, reject) => {
    waiting.set(++calls, { resolve, reject });
    native.postMessage(JSON.stringify({ id: calls, method, value }));
  });

  native.onmessage = ({ data }) => {
    const { id, value, error, event } = JSON.parse(data);
    if (event === "received") {
      input?.enqueue(Uint8Array.from(atob(value), (c) => c.charCodeAt(0)));
    } else if (event === "pairing") {
      onPairing();
    } else if (event === "closed") {
      input?.error(new Error("closed"));
      input = null;
    } else {
      const { resolve, reject } = waiting.get(id);
      waiting.delete(id);
      if (error) reject(new Error(error));
      else resolve(value);
    }
  };

  function base64(bytes) {
    let text = "";
    for (const b of bytes) text += String.fromCharCode(b);
    return btoa(text);
  }

  const makePort = (open) => ({
    getInfo: () => ({ usbVendorId: 0x303a, usbProductId: 0x1001 }), // the only kind there is a list of

    async open(options) {
      await open(options);
      this.readable = new ReadableStream({
        start(controller) { input = controller; },
        cancel() { input = null; },
      });
      this.writable = new WritableStream({
        write: (bytes, { signal }) => new Promise((done, failed) => {
          signal.addEventListener("abort", () => failed(signal.reason));
          call("write", base64(bytes)).then(done, failed);
        }),
      });
    },

    setSignals: ({ dataTerminalReady: dtr, requestToSend: rts }) => call("signals", { dtr, rts }), // only over USB

    close: () => call("close"),
  });

  Object.defineProperty(navigator, "serial", {
    value: { getPorts: async () => (await call("ports")).map((name) => makePort(() => call("open", name))) },
  });

  // What bluetooth.js does on the Mac. The display is already open when this returns the port, if there is one.
  window.bluetoothPort = async (pairing) => {
    onPairing = pairing;
    return await call("openNear") ? makePort(async () => {}) : null;
  };

  window.app = {
    load: async () => JSON.parse(await call("load")),
    save: (settings) => call("save", JSON.stringify(settings)),
    watching: (on) => call("watching", on),
    wireless: (on) => call("wireless", on),
    busy: (on) => call("busy", on),
    connected: async () => {}, // Android itself remembers which display opens the app
  };
})();
