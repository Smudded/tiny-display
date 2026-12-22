// Draws the marquee's text and packs it the way the display wants it: see firmware/src/marquee.h.
import { BLOCK, MAX_MESSAGE } from "./display.js";

const PIECE = 8 * BLOCK; // text is drawn this wide at a time, as very wide canvases do not work

export class TooLong extends Error {}

async function deflate(bytes) {
  const stream = new Blob([bytes]).stream().pipeThrough(new CompressionStream("deflate"));
  return new Uint8Array(await new Response(stream).arrayBuffer());
}

// rotation: how the display is held; 90 and 270 are landscape.
export async function marqueeMessage({ text, points, color, background, rotation }) {
  const landscape = rotation % 180 === 90, backward = rotation === 90 || rotation === 180;
  const width = landscape ? 320 : 172, height = landscape ? 172 : 320;
  text = text.trim().replace(/\s+/g, " ");

  const canvas = new OffscreenCanvas(PIECE, height);
  const context = canvas.getContext("2d", { willReadFrequently: true });
  context.font = `bold ${points}px system-ui, "Apple Color Emoji"`;
  // Leave a gap before it repeats, and never show the same text twice at once unless it is long.
  const length = Math.max(Math.ceil(context.measureText(text).width) + points, width);
  const count = Math.ceil(length / BLOCK);
  const baseline = Math.round((height + context.measureText("H").actualBoundingBoxAscent) / 2);

  const blocks = new Array(count);
  for (let first = 0; first < count; first += PIECE / BLOCK) {
    context.fillStyle = background;
    context.fillRect(0, 0, PIECE, height);
    context.fillStyle = color;
    context.fillText(text, -first * BLOCK, baseline);
    for (let i = 0; i < PIECE / BLOCK && first + i < count; i++) {
      const { data } = context.getImageData(i * BLOCK, 0, BLOCK, height);
      const block = new Uint8Array(BLOCK * height * 2);
      for (let y = 0; y < height; y++)
        for (let x = 0; x < BLOCK; x++) {
          // Turn it to how the screen is built; a backward message also has its blocks reversed.
          const at = rotation === 90 ? (BLOCK - 1 - x) * height + y
            : rotation === 270 ? x * height + height - 1 - y
            : rotation === 180 ? (height - 1 - y) * BLOCK + BLOCK - 1 - x
            : y * BLOCK + x;
          const p = 4 * (y * BLOCK + x);
          const v = data[p] >> 3 << 11 | data[p + 1] >> 2 << 5 | data[p + 2] >> 3;
          block[2 * at] = v >> 8;
          block[2 * at + 1] = v;
        }
      blocks[backward ? count - 1 - first - i : first + i] = deflate(block);
    }
  }

  const packed = await Promise.all(blocks);
  const start = 4 + 4 * count;
  const total = packed.reduce((sum, b) => sum + b.length, start);
  if (total > MAX_MESSAGE) throw new TooLong("the message is too long at this size");
  const message = new Uint8Array(total), view = new DataView(message.buffer);
  view.setUint8(0, landscape);
  view.setUint8(1, backward);
  view.setUint16(2, count, true);
  let end = 0;
  packed.forEach((b, i) => {
    message.set(b, start + end);
    end += b.length;
    view.setUint32(4 + 4 * i, end, true);
  });
  return message;
}
