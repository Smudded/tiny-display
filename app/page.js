// The window: keeps the form, the settings file and the display in step.
import { forgetBluetooth } from "./bluetooth.js";
import { Display, Silent, TooOld } from "./display.js";
import { flash } from "./flash.js";
import { TooLong, marqueeMessage } from "./marquee.js";
import { PALETTES } from "./palettes.js";
import { download, latest } from "./update.js";

const HOT = 80; // °C inside the chip. It bears more, but by then the air around it is too warm.
const SETTLE = 1000; // ms without changes before the display saves them, as that makes it pause
const NUMERIC = new Set(["speed", "points", "brightness", "rotation", "liquid_level", "liquid_boat", "stickman_objects", "maze_size", "maze_holes", "room_tree", "iridescent_detail", "iridescent_flow", "world_pace", "tree_pace"]);

const form = document.getElementById("form");
const statusLine = document.getElementById("status");
const preview = document.getElementById("preview");
const temperatureLine = document.getElementById("temperature");
const watching = document.getElementById("watching");
const wireless = document.getElementById("wireless");
const sleep = (ms) => new Promise((done) => setTimeout(done, ms));

let settings;
let changed = 0, fileSaved = true, saved = false, tooLong = null, finishing = false;
let screenChosen = false; // whether a screen was chosen here that the display has not been told about
const tooOld = new Set(); // the screens that the display's firmware does not have
let display = null, sent = {}, previewed = 0;
let previewAt = -Infinity, previewOf = ""; // when the last preview came, and of which screen
let pairing = false; // whether the display shows a code that has to be typed
let usbFails = false; // whether it is plugged in, but cannot be used that way
let silent = false; // whether it is plugged in, but does not answer

// ---- The form

function readForm() {
  const values = Object.fromEntries(new FormData(form));
  for (const name of NUMERIC) values[name] = Number(values[name]);
  return values;
}

function decorate() {
  for (const input of form.querySelectorAll("input[type=range]"))
    input.closest("label").querySelector("output").textContent = input.value + input.dataset.unit;
  for (const group of form.querySelectorAll("[data-screen]")) group.hidden = group.dataset.screen !== settings.screen;
  document.getElementById("palette").textContent = settings.palette;
  const wide = settings.screen === "marquee" && settings.rotation % 180 === 90;
  document.getElementById("device").className = "device " + (wide ? "wide" : "tall");
}

function formChanged() {
  settings = readForm();
  changed = performance.now();
  fileSaved = saved = false;
  decorate();
  report();
}

form.addEventListener("input", ({ target }) => {
  if (target.name === "screen") screenChosen = true;
  formChanged();
});
// The palettes, to pick one or to flip through.
const palettes = document.getElementById("palettes");
for (const [name, colors] of Object.entries(PALETTES)) {
  const label = document.createElement("label"), input = document.createElement("input"), swatch = document.createElement("span");
  Object.assign(input, { type: "radio", name: "palette", value: name });
  input.setAttribute("aria-label", name);
  label.title = name;
  swatch.style.background = `linear-gradient(120deg, ${[...colors, colors[0]].join(", ")})`;
  label.append(input, swatch);
  palettes.append(label);
}
form.elements.palette.value = Object.keys(PALETTES)[0];
for (const button of document.querySelectorAll("[data-flip]"))
  button.addEventListener("click", () => {
    const names = Object.keys(PALETTES);
    const at = names.indexOf(settings.palette) + Number(button.dataset.flip);
    form.elements.palette.value = names[(at + names.length) % names.length];
    formChanged();
  });

form.addEventListener("submit", (e) => e.preventDefault());

// What keeps the display from showing the settings.
const problem = () => (settings.screen === "marquee" ? tooLong
  : tooOld.has(settings.screen) ? "the display needs its new firmware for this" : null);

function report(trouble) {
  const [message, bad] = installed !== null ? [`Updating, keep it plugged in… ${Math.floor(installed * 100)}%`, false]
    : pairing ? ["Type the code that the display shows", false]
    : trouble ? [`Cannot use the display: ${trouble}`, true]
    : !display ? [wireless.checked ? "Looking for the display, plugged in or near" : "Plug in the display to update it", false]
    : problem() ? [`Not shown: ${problem()}`, true]
    : saved ? [display.wireless ? "Saved on the display, over Bluetooth" : "Saved on the display, safe to unplug", false]
    : [display.wireless ? "Saving over Bluetooth…" : "Saving, keep it plugged in…", false];
  if (statusLine.textContent !== message) statusLine.textContent = message;
  statusLine.classList.toggle("bad", bad);
  decorateTemperature();
  decorateTricks();
  document.getElementById("boatless").hidden = !(tooOld.has("boat") && settings.liquid_boat);
  plant.disabled = !display || tooOld.has("tree");
  decorateFirmware();
}

function decorateTemperature() {
  const celsius = display?.temperature ?? null, hot = celsius >= HOT;
  const message = celsius === null ? "" : `The display's chip is at ${Math.round(celsius)} °C (${Math.round(celsius * 1.8 + 32)} °F)`
    + (hot ? ", which is hot. Give it more air, or lower the brightness." : "");
  if (temperatureLine.textContent !== message) temperatureLine.textContent = message;
  temperatureLine.classList.toggle("bad", hot);
}

// ---- The display

// Call a method of the display, unless the last call of this kind was the same.
async function send(kind, method, ...args) {
  const call = JSON.stringify([method, args]);
  if (sent[kind] === call) return;
  if (method === "marquee") {
    try {
      await display.marquee(await marqueeMessage(...args));
      tooLong = null;
    } catch (e) {
      if (!(e instanceof TooLong)) throw e;
      tooLong = e.message;
    }
  } else {
    try {
      await display[method](...args);
      tooOld.delete(kind);
    } catch (e) {
      if (!(e instanceof TooOld)) throw e;
      tooOld.add(kind);
    }
  }
  sent[kind] = call;
}

// Follow the display when it was twisted on to another screen, now or while it was not connected.
// What was chosen here since then goes first.
async function follow() {
  const s = settings, screen = await display.showing();
  if (!screen || screenChosen || s !== settings) return;
  sent.screen = JSON.stringify(["show", [screen]]); // no need to tell it, which could undo the next twist
  if (screen === s.screen) return;
  form.elements.screen.value = screen;
  formChanged();
}

async function configure() {
  if (!problem()) await follow();
  const s = settings;
  await send("brightness", "brightness", s.brightness);
  await send("speed", "speed", s.speed);
  // All of them, as a twist can bring up any.
  await send("liquid", "liquid", s.liquid_color, s.liquid_level);
  await send("boat", "boat", s.liquid_boat);
  await send("stickman", "stickman", s.stickman_color, s.stickman_objects);
  await send("maze", "maze", s.maze_color, s.maze_size, s.maze_holes);
  await send("room", "room", s.room_color, s.room_tree);
  await send("iridescent", "iridescent", PALETTES[s.palette], s.iridescent_detail, s.iridescent_flow);
  await send("world", "world", s.world_pace);
  await send("pet", "pet", s.pet_color);
  await send("tree", "tree", s.tree_pace);
  const { text, points, color, background, rotation } = s;
  await send("marquee", "marquee", { text, points, color, background, rotation });
  if (problem()) return;
  await send("screen", "show", s.screen);
  if (screenChosen && s === settings) {
    screenChosen = false;
    fileSaved = false;
  }
  if (!saved && (finishing || performance.now() - changed > SETTLE)) {
    await display.save();
    saved = s === settings;
  }
}

// ---- The stick figure's tricks

const tricks = [...document.querySelectorAll("[data-trick]")];
let trick = null; // the button that was pressed last, until the display knows

function decorateTricks() {
  const old = tooOld.has("trick");
  const lacks = (button) => old || (display && version < (button.dataset.since ?? 0)); // that firmware does not have it
  document.getElementById("trickless").hidden = !tricks.some(lacks);
  for (const button of tricks) {
    button.disabled = !display || lacks(button) || (settings.stickman_objects === 0 && "objects" in button.dataset);
    button.classList.toggle("asked", button === trick);
  }
}

for (const button of tricks)
  button.addEventListener("click", () => {
    trick = button;
    decorateTricks();
  });

async function askTrick() {
  if (settings.screen !== "stickman") trick = null;
  if (!trick || sent.screen !== JSON.stringify(["show", ["stickman"]])) return;
  const button = trick;
  try {
    await display.trick(button.dataset.trick);
  } catch (e) {
    if (!(e instanceof TooOld)) throw e;
    tooOld.add("trick");
  }
  if (trick === button) trick = null;
}

// ---- The world's chronicle

const AGES = ["stone", "bronze", "iron", "sails", "printing", "steam", "lightning", "the sky"]; // as in firmware/src/world.h
const readEvery = () => (display.wireless ? 15000 : 3000); // ms, as it takes a while over Bluetooth
const chronicle = document.getElementById("chronicle"), smaller = document.getElementById("smaller"), renew = document.getElementById("renew");
let chronicleRead = 0, chronicleShown = "", renewing = false;
let seen = null; // the year when it was last looked at, before now

function remember(year) {
  try {
    const before = Number(localStorage.getItem("worldYear"));
    seen = seen === null ? before : seen;
    if (year < before || year < seen) seen = 0; // another world
    localStorage.setItem("worldYear", year);
  } catch {
    seen = 0;
  }
}

async function showChronicle() {
  if (renewing) {
    await display.newWorld(settings.world_pace);
    renewing = false;
    chronicleRead = performance.now() - readEvery() + 1000; // it takes a moment to begin
    return;
  }
  if (settings.screen !== "world" || tooOld.has("world") || performance.now() - chronicleRead < readEvery()) return;
  chronicleRead = performance.now();
  const { year, people, nations, age, largest, events } = await display.chronicle(smaller.checked);
  remember(year);
  document.getElementById("worldnow").textContent = `Year ${year}. ` + (nations
    ? `${people.toLocaleString("en")} people in ${nations} ${nations === 1 ? "nation" : "nations"}. Largest: the ${largest}, in the age of ${AGES[age]}.`
    : "No one lives here.");
  const shown = JSON.stringify([events.length, events.at(-1), events[0], seen, smaller.checked]);
  if (shown === chronicleShown) return;
  chronicleShown = shown;
  const items = events.reverse().map((e) => {
    const item = document.createElement("li"), when = document.createElement("span");
    when.textContent = e.year;
    item.append(when, e.text);
    item.classList.toggle("great", e.weight === 5);
    return item;
  });
  const old = seen ? events.findIndex((e) => e.year <= seen) : -1;
  if (old > 0) {
    const line = document.createElement("li");
    line.className = "seen";
    line.textContent = `You last looked in year ${seen}`;
    items.splice(old, 0, line);
  }
  chronicle.replaceChildren(...items);
}

smaller.addEventListener("change", (e) => {
  e.stopPropagation(); // not a setting
  chronicleRead = 0;
});
smaller.addEventListener("input", (e) => e.stopPropagation());

// What cannot be brought back takes two clicks.
function askTwice(button, question, go) {
  let usual = button.textContent, asking = 0;
  function ask(on) {
    clearTimeout(asking);
    asking = on ? setTimeout(ask, 5000, false) : 0;
    button.textContent = on ? question : usual;
    button.classList.toggle("sure", on);
  }
  button.addEventListener("click", () => {
    const sure = asking !== 0;
    ask(!sure);
    if (sure) go();
  });
  // To give the button another text, which starts it anew.
  return (text) => {
    if (text === usual) return;
    usual = text;
    ask(false);
  };
}
askTwice(renew, "Click again to end this world", () => { renewing = true; });

// ---- The tree

const plant = document.getElementById("plant");
let planting = false;

askTwice(plant, "Click again to lose this tree", () => { planting = true; });

async function plantTree() {
  if (!planting) return;
  await display.newTree(settings.tree_pace);
  planting = false;
}

// ---- The display's firmware

const LOOK_EVERY = 6 * 3600e3, LOOK_AGAIN = 5 * 60e3; // ms between looks for new firmware, and after one that failed

// Made when the app is packaged, so it is not there when trying out the page.
const bundled = await import("./firmware.js").then((module) => module.default, () => null);
const firmwarePanel = document.getElementById("firmware"), install = document.getElementById("install");
const progressBar = document.getElementById("installed");
let published = null; // the newest that there is, as far as is known
let lookAt = 0; // when to look for it again
let version = null; // what the display has
let downloading = false;
let installing = false; // whether it was asked for
let installed = null; // how much of it is done, while it goes on
let installFailure = null;

const nameInstall = askTwice(install, "Click again, and keep it plugged in", () => {
  installing = true;
  installFailure = null;
  decorateFirmware();
});

// Does not wait for the answer. Without one there still is what the app brought along.
function look() {
  if (performance.now() < lookAt) return;
  lookAt = performance.now() + LOOK_EVERY;
  latest().then((found) => { published = found; }, (e) => {
    lookAt = performance.now() + LOOK_AGAIN;
    console.warn(`Could not look for new firmware: ${e.message}`);
  });
}

// What to install: the published firmware if it is newer than what the app brought along.
const best = () => (published?.usable && !(bundled?.version >= published.version) ? published : bundled);

function decorateFirmware() {
  const firmware = best();
  firmwarePanel.hidden = !firmware || (!display && !silent && installed === null && !installFailure);
  if (firmwarePanel.hidden) return;
  const old = display && version < firmware.version;
  const [message, action] = downloading ? ["Downloading the firmware…", "Updating…"]
    : installed !== null || installing ? ["Do not unplug the display or close this app until it is done.", "Updating…"]
    : !display ? [silent || !installFailure
      ? "What is plugged in does not answer. If it is the display, installing its firmware can repair it. On anything else, this replaces what is there."
      : "Plug in the display to try again.", "Install the firmware"]
    : old ? [`There is new firmware for the display, version ${firmware.version}. It has ${version ? `version ${version}` : "an older one"}.`, "Update the display"]
    : version > firmware.version ? [`The display has firmware version ${version}, which is newer than version ${firmware.version}, the newest that this app can install.`, `Go back to version ${firmware.version}`]
    : [`The display has firmware version ${version}, the newest that this app can install.`, "Install it again"];
  const beyond = display && !installing && published && !published.usable && published.version > version
    && `Version ${published.version} needs a newer version of this app.`;
  const note = [installFailure && `The update failed: ${installFailure}.`, message, beyond, display?.wireless && "This needs the display plugged in here."];
  const text = note.filter(Boolean).join(" ");
  const line = document.getElementById("firmwarenote");
  if (line.textContent !== text) line.textContent = text;
  nameInstall(action);
  install.disabled = installed !== null || installing || (display ? display.wireless : !silent);
  progressBar.hidden = installed === null;
  progressBar.value = installed ?? 0;
  // Where it is seen at once if there is something to do, or else out of the way.
  const place = old || !display ? "beforebegin" : "afterend";
  if (firmwarePanel.dataset.place !== place) form.insertAdjacentElement(place, firmwarePanel);
  firmwarePanel.dataset.place = place;
}

async function fetchFirmware() {
  const wanted = best();
  if (wanted === bundled) return bundled;
  downloading = true;
  report();
  try {
    return await download(wanted);
  } catch (e) {
    console.warn(`Could not download the firmware: ${e.message}`);
    // A display that works can wait, but one that does not is better off with what is here.
    if (!display && bundled) return bundled;
    throw new Error(`version ${wanted.version} could not be downloaded`);
  } finally {
    downloading = false;
  }
}

async function installFirmware() {
  let firmware;
  try {
    firmware = await fetchFirmware();
  } catch (e) {
    installFailure = e.message;
    return;
  } finally {
    installing = false;
  }
  if (finishing) return; // the app was closed meanwhile
  installed = 0;
  await display?.close();
  display = null;
  clearPreview();
  report();
  await window.app.busy(true);
  try {
    await flash(Display.onlyPort, firmware, (part) => {
      installed = part;
      report();
    });
    silent = false;
  } catch (e) {
    installFailure = e.message;
  } finally {
    installed = null;
    await window.app.busy(false);
  }
}

// ms, over Bluetooth, where one takes a second or two. Meanwhile the room, which has no time to spare, misses some frames.
const previewEvery = () => (settings.screen === "room" ? 15000 : 2000);

async function showPreview() {
  // What is being changed goes first.
  const now = performance.now(), { screen, rotation } = settings;
  if (display.wireless && (now < changed + 500 || (screen === previewOf && now < previewAt + previewEvery()))) return;
  const angle = screen === "marquee" ? rotation : 0;
  const image = await createImageBitmap(await display.snapshot());
  const wide = angle % 180 === 90;
  preview.width = wide ? 160 : 86;
  preview.height = wide ? 86 : 160;
  const context = preview.getContext("2d");
  context.translate(preview.width / 2, preview.height / 2);
  context.rotate(angle * Math.PI / 180); // the display is held turned the other way
  context.drawImage(image, -43, -80);
  previewed++;
  previewAt = performance.now();
  previewOf = screen;
}

function clearPreview() {
  preview.width = preview.width; // also undoes how it was turned
  previewOf = ""; // so that the next one comes at once
}

// USB goes first, as it is faster.
async function connect() {
  let failure = null, found = null;
  try {
    found = await Display.find();
  } catch (e) {
    failure = e;
  }
  usbFails = failure !== null;
  silent = failure instanceof Silent;
  if (found || !wireless.checked || finishing) {
    if (failure) throw failure;
    return found;
  }
  try {
    return await Display.findNear(() => {
      pairing = true;
      report();
    });
  } catch (e) {
    throw failure ?? e;
  } finally {
    pairing = false;
  }
}

// Whether to go on without Bluetooth, as it was switched off or the display is plugged in now.
async function outgrown() {
  if (!display.wireless) return false;
  if (!wireless.checked) return true;
  const pluggedIn = await Display.pluggedIn().catch(() => false);
  if (!pluggedIn) usbFails = false;
  return pluggedIn && !usbFails;
}

async function run() {
  for (let tries = 0; ;) {
    // Before closing, have the display save the last changes; try again if that goes wrong.
    if (finishing && (saved || problem() || tries++ === 5)) break;
    try {
      if (!finishing) look();
      if (installing && !finishing) await installFirmware();
      if (!display) {
        display = await connect();
        if (display) {
          version = await display.version();
          sent = {};
          tooOld.delete("trick"); // it may be another one, or have been updated
          saved = false;
          if (!display.wireless) window.app.connected();
        } else if (finishing) {
          break;
        }
      }
      if (display) {
        await configure();
        if (!finishing) await askTrick();
        if (!finishing) await showChronicle();
        if (!finishing) await plantTree();
        if (!finishing) await showPreview();
        if (saved && !finishing && await outgrown()) {
          await display.close();
          display = null;
          clearPreview();
        }
      }
      if (!fileSaved && (finishing || performance.now() - changed > SETTLE)) await saveFile();
      report();
    } catch (e) {
      const lost = display;
      display = null;
      trick = null;
      planting = false; // not some other time, when nobody expects it
      if (!silent) installing = false;
      saved = false;
      clearPreview();
      await lost?.close();
      report(e.message === "it was unplugged" ? null : e.message);
    }
    if (finishing) continue;
    await sleep(!display ? 700 : display.wireless ? 150 : 30);
  }
  if (!fileSaved) await saveFile();
  await display?.close();
  display = null;
}

async function saveFile() {
  const s = settings;
  const chosen = screenChosen;
  await window.app.save({ ...s, screenChosen: chosen });
  fileSaved = s === settings && chosen === screenChosen;
}

// ---- Start and end

// Anything unusable in the file is ignored, as a control only takes values that fit it.
const { screenChosen: waiting, ...stored } = await window.app.load();
screenChosen = waiting === true;
for (const [name, value] of Object.entries(stored)) {
  const control = form.elements[name];
  if (!control) continue;
  const before = control.value;
  control.value = name === "text" ? String(value).slice(0, control.maxLength) : value;
  if (control.value === "" && name !== "text") control.value = before;
}
settings = readForm();
decorate();
watching.checked = await window.app.watching();
watching.addEventListener("change", async () => {
  watching.checked = await window.app.watching(watching.checked);
});
wireless.checked = await window.app.wireless();
wireless.addEventListener("change", async () => {
  if (!wireless.checked) forgetBluetooth();
  wireless.checked = await window.app.wireless(wireless.checked);
  report();
});

let running = null;

// The Android app calls this when it is back in sight.
window.resume = () => {
  finishing = false;
  running ??= run().then(() => {
    running = null;
    if (!finishing) window.resume(); // it came back while the last run was ending
  });
};

// The app calls this before it closes the window, and the Android app when it goes out of sight.
window.finish = () => {
  finishing = true;
  return running;
};

window.resume();
