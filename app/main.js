// The app: a window for editing, which talks to the display itself (see page.js), and a watch for
// the display being plugged in.
const { app, BrowserWindow, Menu, Tray, ipcMain, nativeImage, powerSaveBlocker, screen, session } = require("electron");
const { execFile } = require("node:child_process");
const fs = require("node:fs");
const path = require("node:path");

const USB_VENDOR = 0x303a, USB_PRODUCT = 0x1001;
const LOOK_EVERY = 1500; // ms

let window = null, tray = null, quitting = false;
let awake = null; // set while the display is being updated, during which the window stays open and the computer awake

function setBusy(on) {
  if (on) awake ??= powerSaveBlocker.start("prevent-app-suspension");
  else if (awake !== null) {
    powerSaveBlocker.stop(awake);
    awake = null;
  }
}

// ---- What is kept between runs: the page's settings, and which displays have been connected.

const file = (name) => path.join(app.getPath("userData"), name);

function load(name, otherwise) {
  try {
    return JSON.parse(fs.readFileSync(file(name), "utf8"));
  } catch {
    return otherwise;
  }
}

function store(name, value) {
  fs.mkdirSync(app.getPath("userData"), { recursive: true });
  fs.writeFileSync(file(name + ".tmp"), JSON.stringify(value, null, 2));
  fs.renameSync(file(name + ".tmp"), file(name));
}

// ---- The window

function openWindow() {
  if (window) {
    if (window.isMinimized()) window.restore();
    window.show();
    return;
  }
  app.dock?.show();
  window = new BrowserWindow({
    width: 620, height: Math.min(1000, screen.getPrimaryDisplay().workAreaSize.height), minWidth: 380, minHeight: 480,
    title: "Tiny Display",
    titleBarStyle: "hiddenInset",
    backgroundColor: "#161918",
    webPreferences: { preload: path.join(__dirname, "preload.js"), backgroundThrottling: false },
  });
  window.webContents.on("select-bluetooth-device", chooseFrom);
  window.loadFile("index.html");
  window.webContents.setWindowOpenHandler(() => ({ action: "deny" }));
  window.webContents.on("will-navigate", (e) => e.preventDefault());

  // Closing the window lets go of the display, so let it save the last changes first.
  let finishing = false;
  window.on("close", async (e) => {
    e.preventDefault();
    if (awake !== null) quitting = false; // which it was if this came from quitting
    if (finishing || awake !== null) return;
    finishing = true;
    window.hide();
    const timeout = new Promise((done) => setTimeout(done, 10000));
    await Promise.race([window.webContents.executeJavaScript("finish()").catch(() => {}), timeout]);
    window.destroy();
  });
  window.webContents.on("render-process-gone", () => setBusy(false));
  window.on("closed", () => {
    window = null;
    if (quitting || !watching()) app.quit();
    else app.dock?.hide();
  });
}

// ---- Bluetooth. The page looks for a display, and this picks it from those that are near.

const LISTEN = 5000; // ms

function setWireless(on) {
  const { bluetooth, ...rest } = load("app.json", {});
  // Switching it off and on again also makes it take another display.
  store("app.json", { ...rest, bluetooth: on ? { ...bluetooth, on } : { on } });
}

let pick = null; // answers the page's current search

function chooseFrom(event, devices, answer) {
  event.preventDefault();
  pick = answer;
  const { bluetooth = {} } = load("app.json", {});
  const device = bluetooth.display ? devices.find((d) => d.deviceId === bluetooth.display) : devices[0];
  if (!device) return; // this is called again when there are more
  if (!bluetooth.display) store("app.json", { ...load("app.json", {}), bluetooth: { ...bluetooth, display: device.deviceId } });
  pick = null;
  answer(device.deviceId);
}

async function chooseBluetooth(page) {
  const enough = setTimeout(() => {
    pick?.("");
    pick = null;
  }, LISTEN);
  try {
    // The page may only look as if the user had clicked on something, which is what true means.
    await page.executeJavaScript("chooseBluetooth()", true);
  } finally {
    clearTimeout(enough);
    pick = null;
  }
}

// ---- Opening by itself when the display is plugged in

const watching = () => load("app.json", {}).openWhenPluggedIn === true;

function setWatching(on) {
  store("app.json", { ...load("app.json", {}), openWhenPluggedIn: on });
  // It can only notice the display while it is running.
  if (app.isPackaged) app.setLoginItemSettings({ openAtLogin: on });
  updateTray();
}

function updateTray() {
  if (watching() && !tray) {
    tray = new Tray(nativeImage.createFromPath(path.join(__dirname, "trayTemplate.png")));
    tray.setToolTip("Tiny Display");
    tray.setContextMenu(Menu.buildFromTemplate([
      { label: "Edit Display…", click: openWindow },
      { type: "separator" },
      { label: "Quit Tiny Display", click: () => app.quit() },
    ]));
  } else if (!watching() && tray) {
    tray.destroy();
    tray = null;
  }
}

const serialPorts = () => fs.readdirSync("/dev").filter((name) => name.startsWith("cu.usbmodem"));

// The displays plugged in now, as { port, serial }. Other boards by the same maker look the same.
function findDisplays() {
  return new Promise((done) => {
    execFile("/usr/sbin/ioreg", ["-r", "-c", "IOUSBHostDevice", "-l", "-w0"], { maxBuffer: 1 << 26 }, (error, text) => {
      if (error) return done([]);
      // One part for each device. What is plugged into a hub is also listed in the hub's part, after
      // the hub's own values, so only the first of each value counts.
      done(text.split(/^\+-o /m).slice(1).flatMap((part) => {
        const value = (name) => part.match(new RegExp(`"${name}" = "?([^"\\n]*)`))?.[1];
        if (Number(value("idVendor")) !== USB_VENDOR || Number(value("idProduct")) !== USB_PRODUCT) return [];
        return [{ port: value("IOCalloutDevice")?.replace("/dev/", ""), serial: value("USB Serial Number") }];
      }));
    });
  });
}

function watch() {
  let before = new Set(serialPorts());
  const missing = new Map(); // how often in a row a port was not there
  setInterval(async () => {
    const now = new Set(serialPorts());
    for (const port of before) {
      // A port that is gone only for a moment was not unplugged; the board restarted.
      const times = now.has(port) ? 0 : (missing.get(port) ?? 0) + 1;
      missing.set(port, times);
      if (times >= 2) {
        before.delete(port);
        missing.delete(port);
      }
    }
    const added = [...now].filter((port) => !before.has(port));
    for (const port of added) before.add(port);
    if (!added.length || !watching()) return;
    const known = load("app.json", {}).displays ?? [];
    const displays = await findDisplays();
    if (displays.some((d) => added.includes(d.port) && (!known.length || known.includes(d.serial)))) openWindow();
  }, LOOK_EVERY);
}

// ---- Start

if (!app.requestSingleInstanceLock()) {
  app.quit();
} else {
  app.on("second-instance", openWindow);
  app.on("activate", openWindow);
  app.on("before-quit", () => { quitting = true; });
  app.on("window-all-closed", () => {}); // decided when the window closes

  ipcMain.handle("load", () => load("settings.json", {}));
  ipcMain.handle("save", (_, settings) => store("settings.json", settings));
  ipcMain.handle("watching", (_, on) => {
    if (typeof on === "boolean") setWatching(on);
    return watching();
  });
  ipcMain.handle("wireless", (_, on) => {
    if (typeof on === "boolean") setWireless(on);
    return load("app.json", {}).bluetooth?.on === true;
  });
  ipcMain.handle("busy", (_, on) => setBusy(on));
  ipcMain.handle("chooseBluetooth", ({ sender }) => chooseBluetooth(sender));
  ipcMain.handle("connected", async () => {
    const displays = await findDisplays();
    const { displays: known = [], ...rest } = load("app.json", {});
    // With several boards there is no telling which of them answered.
    if (displays.length === 1 && displays[0].serial && !known.includes(displays[0].serial))
      store("app.json", { ...rest, displays: [...known, displays[0].serial] });
  });

  app.whenReady().then(() => {
    // The page may use serial ports and, through chooseFrom(), Bluetooth, but nothing else.
    session.defaultSession.setPermissionCheckHandler((_, permission) => permission === "serial");
    session.defaultSession.setPermissionRequestHandler((_, permission, allow) => allow(false));
    session.defaultSession.setDevicePermissionHandler(({ deviceType }) => deviceType === "serial");
    updateTray();
    watch();
    if (app.getLoginItemSettings().wasOpenedAtLogin) app.dock?.hide();
    else openWindow();
  });
}
