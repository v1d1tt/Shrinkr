// Draw the toolbar icon as PNG files at build time (no binary in git).
// The icon: a paper square with an ink frame and three bars that get
// shorter, the last one in the rust accent. A minimal PNG writer: one IDAT
// chunk compressed with Node's zlib, CRC-32 per chunk.
import { deflateSync } from "node:zlib";

const PAPER = [0xf6, 0xf4, 0xee, 0xff];
const INK = [0x1d, 0x1d, 0x1b, 0xff];
const RUST = [0xb3, 0x40, 0x1e, 0xff];

function crc32(buf: Uint8Array): number {
  let c = ~0;
  for (const b of buf) {
    c ^= b;
    for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
  }
  return ~c >>> 0;
}

function chunk(type: string, data: Uint8Array): Buffer {
  const head = Buffer.alloc(8);
  head.writeUInt32BE(data.length, 0);
  head.write(type, 4, "ascii");
  const crc = Buffer.alloc(4);
  crc.writeUInt32BE(crc32(Buffer.concat([head.subarray(4), data])), 0);
  return Buffer.concat([head, data, crc]);
}

export function iconPng(size: number): Buffer {
  const u = size / 16; // design grid: 16 x 16 units
  const pixel = (x: number, y: number): number[] => {
    const gx = x / u, gy = y / u;
    if (gx < 1 || gy < 1 || gx >= 15 || gy >= 15) return INK; // frame
    const bars: [number, number, number[]][] = [[4, 12, INK], [7, 9, INK], [10, 6, RUST]]; // [top row, length, colour]
    for (const [top, len, colour] of bars) {
      if (gy >= top && gy < top + 2 && gx >= 3 && gx < 3 + len) return colour;
    }
    return PAPER;
  };
  const raw = Buffer.alloc((size * 4 + 1) * size);
  for (let y = 0; y < size; y++) {
    raw[y * (size * 4 + 1)] = 0; // filter type: none
    for (let x = 0; x < size; x++) raw.set(pixel(x, y), y * (size * 4 + 1) + 1 + x * 4);
  }
  const ihdr = Buffer.alloc(13);
  ihdr.writeUInt32BE(size, 0);
  ihdr.writeUInt32BE(size, 4);
  ihdr.set([8, 6, 0, 0, 0], 8); // 8-bit RGBA
  return Buffer.concat([
    Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]),
    chunk("IHDR", ihdr),
    chunk("IDAT", deflateSync(raw)),
    chunk("IEND", new Uint8Array()),
  ]);
}

export const ICON_SIZES = [16, 32, 48, 128] as const;
