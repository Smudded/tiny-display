// The window: keeps the form, the settings file and the display in step.
import { Display, TooOld } from "./display.js";
import { TooLong, marqueeMessage } from "./marquee.js";
import { PALETTES } from "./palettes.js";

const SETTLE = 1000; // ms without changes before the display saves them, as that makes it pause
const NUMERIC = new Set(["speed", "points", "brightness", "rotation", "liquid_level", "stickman_objects", "maze_size", "maze_holes", "room_tree", "iridescent_detail", "iridescent_flow"]);

const form = document.getElementById("form");
const statusLine = document.getElementById("status");
const preview = document.getElementById("preview");
const watching = document.getElementById("watching");
const sleep = (ms) => new Promise((done) => setTimeout(done, ms));

let settings;
let changed = 0, fileSaved = true, saved = false, tooLong = null, tooOld = false, finishing = false;
let screenChosen = false; // whether a screen was chosen here that the display has not been told about
let display = null, sent = {}, previewed = 0;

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
  : settings.screen === "iridescent" && tooOld ? "the display needs its new firmware for this" : null);

function report(trouble) {
  const [message, bad] = trouble ? [`Cannot use the display: ${trouble}`, true]
    : !display ? ["Plug in the display to update it", false]
    : problem() ? [`Not shown: ${problem()}`, true]
    : saved ? ["Saved on the display, safe to unplug", false]
    : ["Saving, keep it plugged in…", false];
  if (statusLine.textContent !== message) statusLine.textContent = message;
  statusLine.classList.toggle("bad", bad);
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
  } else if (method === "iridescent") {
    try {
      await display.iridescent(...args);
      tooOld = false;
    } catch (e) {
      if (!(e instanceof TooOld)) throw e;
      tooOld = true;
    }
  } else {
    await display[method](...args);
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
  await send("stickman", "stickman", s.stickman_color, s.stickman_objects);
  await send("maze", "maze", s.maze_color, s.maze_size, s.maze_holes);
  await send("room", "room", s.room_color, s.room_tree);
  await send("iridescent", "iridescent", PALETTES[s.palette], s.iridescent_detail, s.iridescent_flow);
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

async function showPreview() {
  const { screen, rotation } = settings;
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
}

function clearPreview() {
  preview.getContext("2d").clearRect(0, 0, preview.width, preview.height);
}

async function run() {
  for (let tries = 0; ;) {
    // Before closing, have the display save the last changes; try again if that goes wrong.
    if (finishing && (saved || problem() || tries++ === 5)) break;
    try {
      if (!display) {
        display = await Display.find();
        if (display) {
          sent = {};
          saved = false;
          window.app.connected();
        } else if (finishing) {
          break;
        }
      }
      if (display) {
        await configure();
        if (!finishing) await showPreview();
      }
      if (!fileSaved && (finishing || performance.now() - changed > SETTLE)) await saveFile();
      report();
    } catch (e) {
      const lost = display;
      display = null;
      saved = false;
      clearPreview();
      await lost?.close();
      report(e.message === "it was unplugged" ? null : e.message);
    }
    if (finishing) continue;
    await sleep(display ? 30 : 700);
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
