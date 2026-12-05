// ZIP through the real wasm module in Node; zlib checks each entry.
import { inflateRawSync } from "node:zlib";
import { beforeAll, describe, expect, it } from "vitest";
import { dosTime, unzipWithModule, verifyZipWithModule, zipNames, zipWithModule } from "../src/zip.ts";
import type { ShrinkrModule } from "../src/shrinkr-module.ts";
import createModule from "../../build-wasm/shrinkr.mjs";

let mod: ShrinkrModule;
beforeAll(async () => {
  mod = await createModule();
});

const enc = new TextEncoder();
const text = enc.encode("the quick brown fox jumps over the lazy dog. ".repeat(2000));
const noise = new Uint8Array(5000).map((_, i) => (i * 2654435761) >>> 24);

describe("zipNames", () => {
  it("keeps names, makes repeats unique and replaces path separators", () => {
    expect(zipNames(["a.txt", "b.txt", "a.txt", "a.txt", "x/y\\z"])).toEqual([
      "a.txt",
      "b.txt",
      "a (2).txt",
      "a (3).txt",
      "x_y_z",
    ]);
    expect(zipNames(["README", "README", ""])).toEqual(["README", "README (2)", "file"]);
  });
});

describe("dosTime", () => {
  it("packs local date and time into MS-DOS fields", () => {
    const t = new Date(2026, 11, 4, 22, 58, 31).getTime();
    // date: (2026-1980) << 9 | 12 << 5 | 4; time: 22 << 11 | 58 << 5 | 31/2.
    expect(dosTime(t)).toBe((((46 << 9) | (12 << 5) | 4) << 16 | ((22 << 11) | (58 << 5) | 15)) >>> 0);
  });

  it("clamps dates before 1980", () => {
    expect(dosTime(0)).toBe(0x00210000);
  });
});

describe("zip (wasm)", () => {
  it("writes entries that zlib inflates and our reader reads back in order", () => {
    const zip = zipWithModule(mod, [
      { name: "text.txt", data: text, lastModified: 0 },
      { name: "noise.bin", data: noise, lastModified: 0 },
    ], "fast");
    // First local header: method 8, name at 30, data right after it.
    const view = new DataView(zip.buffer, zip.byteOffset);
    expect(view.getUint32(0, true)).toBe(0x04034b50);
    expect(view.getUint16(8, true)).toBe(8);
    const packed = view.getUint32(18, true);
    const body = zip.subarray(30 + 8, 30 + 8 + packed);
    expect(Buffer.from(inflateRawSync(body)).equals(Buffer.from(text))).toBe(true);

    const back = unzipWithModule(mod, zip, text.length + noise.length);
    expect(back.ok).toBe(true);
    if (!back.ok) return;
    expect(back.entries.map((e) => e.name)).toEqual(["text.txt", "noise.bin"]);
    expect(Buffer.from(back.entries[1].data).equals(Buffer.from(noise))).toBe(true);
  });

  it("max mode is not larger than fast mode", () => {
    const files = [{ name: "text.txt", data: text, lastModified: 0 }];
    expect(zipWithModule(mod, files, "max").length).toBeLessThanOrEqual(zipWithModule(mod, files, "fast").length);
  });

  it("checks every entry against its original", async () => {
    const files = [
      { name: "a.txt", data: text, lastModified: 0 },
      { name: "b.bin", data: noise, lastModified: 0 },
    ];
    const zip = zipWithModule(mod, files, "fast");
    const good = await verifyZipWithModule(mod, zip, files);
    expect(good.match).toBe(true);
    expect(good.decodedSize).toBe(text.length + noise.length);

    const other = [files[0], { name: "b.bin", data: noise.map((b) => b ^ 1), lastModified: 0 }];
    const bad = await verifyZipWithModule(mod, zip, other);
    expect(bad.match).toBe(false);

    const broken = zip.slice(0, zip.length - 3);
    const err = await verifyZipWithModule(mod, broken, files);
    expect(err.match).toBe(false);
    expect(err.error).toBeTruthy();
  });
});
