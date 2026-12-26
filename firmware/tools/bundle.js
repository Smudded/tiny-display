// Builds the firmware and puts it in the apps, as app/firmware.js, for app/flash.js to put on a display.
//
// It is cut into pieces that are each packed by themselves, so the app can skip the pieces that a display already has.
const { execFileSync } = require("node:child_process");
const { createHash } = require("node:crypto");
const fs = require("node:fs");
const os = require("node:os");
const path = require("node:path");
const { deflateSync } = require("node:zlib");

const PIECE = 0x10000, SECTOR = 0x1000; // flash is erased in sectors

const project = path.join(__dirname, "..");
const own = path.join(project, "../.venv/bin/pio");
execFileSync(fs.existsSync(own) ? own : "pio", ["run", "-d", project], { stdio: ["ignore", "ignore", "inherit"] });

const built = path.join(project, ".pio/build/tiny");
const platformio = process.env.PLATFORMIO_CORE_DIR ?? path.join(os.homedir(), ".platformio");
// The same files at the same places as "pio run -t upload".
const parts = [
  [0x0, path.join(built, "bootloader.bin")],
  [0x8000, path.join(built, "partitions.bin")],
  [0xe000, path.join(platformio, "packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin")],
  [0x10000, path.join(built, "firmware.bin")],
];

const pieces = parts.flatMap(([start, file]) => {
  const content = fs.readFileSync(file);
  const all = Buffer.alloc(Math.ceil(content.length / SECTOR) * SECTOR, 0xff);
  content.copy(all);
  return Array.from({ length: Math.ceil(all.length / PIECE) }, (_, i) => {
    const piece = all.subarray(i * PIECE, (i + 1) * PIECE);
    return {
      at: start + i * PIECE,
      size: piece.length,
      md5: createHash("md5").update(piece).digest("hex"),
      packed: deflateSync(piece, { level: 9 }).toString("base64"),
    };
  });
});

const version = Number(fs.readFileSync(path.join(project, "src/version.h"), "utf8").match(/VERSION = (\d+);/)[1]);
const target = path.join(project, "../app/firmware.js");
fs.writeFileSync(target, `// Made by firmware/tools/bundle.js\nexport default ${JSON.stringify({ version, pieces })};\n`);
console.log(`Firmware version ${version} is in app/firmware.js, ${Math.round(fs.statSync(target).size / 1000)} kB`);
