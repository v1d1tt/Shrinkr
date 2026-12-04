// A minimal PNG writer for the tests, built on Node's zlib: an input that
// does not come from our own C++ writer.
import { crc32, deflateSync } from "node:zlib";

function chunk(type: string, body: Uint8Array): Buffer {
  const len = Buffer.alloc(4);
  len.writeUInt32BE(body.length);
  const tb = Buffer.concat([Buffer.from(type, "latin1"), body]);
  const crc = Buffer.alloc(4);
  crc.writeUInt32BE(crc32(tb) >>> 0);
  return Buffer.concat([len, tb, crc]);
}

// RGBA, 8 bits, filter 0 on every row, zlib level 1.
export function nodePng(width: number, height: number, rgba: Uint8Array): Uint8Array {
  const raw = Buffer.alloc(height * (1 + width * 4));
  for (let y = 0; y < height; y++) {
    raw.set(rgba.subarray(y * width * 4, (y + 1) * width * 4), y * (1 + width * 4) + 1);
  }
  const ihdr = Buffer.alloc(13);
  ihdr.writeUInt32BE(width, 0);
  ihdr.writeUInt32BE(height, 4);
  ihdr.set([8, 6, 0, 0, 0], 8);
  return new Uint8Array(
    Buffer.concat([
      Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]),
      chunk("IHDR", ihdr),
      chunk("IDAT", deflateSync(raw, { level: 1 })),
      chunk("IEND", new Uint8Array()),
    ]),
  );
}

// A photo-like test image: gradients, a disc and a little noise.
export function photoRgba(width: number, height: number, alpha = false): Uint8Array {
  const px = new Uint8Array(width * height * 4);
  let seed = 7;
  const rnd = () => ((seed = (seed * 1103515245 + 12345) >>> 0) >>> 16) % 9;
  for (let y = 0; y < height; y++) {
    for (let x = 0; x < width; x++) {
      const i = (y * width + x) * 4;
      const inDisc = (x - width * 0.6) ** 2 + (y - height * 0.4) ** 2 < (width * 0.2) ** 2;
      px[i] = inDisc ? 230 : Math.round((255 * x) / width) ^ 0;
      px[i + 1] = inDisc ? 200 : Math.round((200 * y) / height) + rnd();
      px[i + 2] = inDisc ? 60 : 150 - Math.round((90 * x * y) / (width * height)) + rnd();
      px[i + 3] = alpha && x < width / 4 ? 0 : 255;
    }
  }
  return px;
}
