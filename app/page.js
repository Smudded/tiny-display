// The window: keeps the form, the settings file and the display in step.
import { Display } from "./display.js";
import { TooLong, marqueeMessage } from "./marquee.js";

const SETTLE = 1000; // ms without changes before the display saves them, as that makes it pause
const NUMERIC = new Set(["speed", "points", "brightness", "rotation", "liquid_level", "stickman_objects"]);

const form = document.getElementById("form");
const statusLine = document.getElementById("status");
const preview = document.getElementById("preview");
const watching = document.getElementById("watching");
const sleep = (ms) => new Promise((done) => setTimeout(done, ms));

let settings;
let changed = 0, fileSaved = true, saved = false, problem = null, finishing = false;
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
  const wide = settings.screen === "marquee" && settings.rotation % 180 === 90;
  document.getElementById("device").className = "device " + (wide ? "wide" : "tall");
}

form.addEventListener("input", () => {
  settings = readForm();
  changed = performance.now();
  fileSaved = saved = false;
  decorate();
  report();
});
form.addEventListener("submit", (e) => e.preventDefault());

function report(trouble) {
  const [message, bad] = trouble ? [`Cannot use the display: ${trouble}`, true]
    : !display ? ["Plug in the display to update it", false]
    : problem ? [`Not shown: ${problem}`, true]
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
      problem = null;
    } catch (e) {
      if (!(e instanceof TooLong)) throw e;
      problem = e.message;
    }
  } else {
    await display[method](...args);
    if (kind === "screen") problem = null;
  }
  sent[kind] = call;
}

async function configure() {
  const s = settings;
  await send("brightness", "brightness", s.brightness);
  await send("speed", "speed", s.speed);
  if (s.screen === "marquee") {
    const { text, points, color, background, rotation } = s;
    await send("screen", "marquee", { text, points, color, background, rotation });
  } else if (s.screen === "liquid") {
    await send("screen", "liquid", s.liquid_color, s.liquid_level);
  } else {
    await send("screen", "stickman", s.stickman_color, s.stickman_objects);
  }
  if (!saved && !problem && (finishing || performance.now() - changed > SETTLE)) {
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
    if (finishing && (saved || problem || tries++ === 5)) break;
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
}

async function saveFile() {
  const s = settings;
  await window.app.save(s);
  fileSaved = s === settings;
}

// ---- Start and end

// Anything unusable in the file is ignored, as a control only takes values that fit it.
for (const [name, value] of Object.entries(await window.app.load())) {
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

const running = run();

// The app calls this before it closes the window.
window.finish = () => {
  finishing = true;
  return running;
};
