// Runs the real wasm module (build-wasm/shrinkr.mjs) in Node and checks the
// output with Node's own zlib. Needs `npm run wasm:build` first; it fails,
// not skips, when the module is missing.
import { gunzipSync } from "node:zlib";
import { beforeAll, describe, expect, it } from "vitest";
import { gzipWithModule } from "../src/gzip.ts";
import type { ShrinkrModule } from "../src/shrinkr-module.ts";
import createModule from "../../build-wasm/shrinkr.mjs";

let mod: ShrinkrModule;
beforeAll(async () => {
  mod = await createModule();
});

function randomBytes(n: number, seed: number): Uint8Array {
  const out = new Uint8Array(n);
  let x = seed;
  for (let i = 0; i < n; i++) {
    x = (x * 1103515245 + 12345) >>> 0;
    out[i] = x >>> 24;
  }
  return out;
}

describe("gzipWithModule (C++ core in wasm)", () => {
  it("round-trips through zlib for many sizes and part sizes", () => {
    for (const n of [0, 1, 65535, 65536, 200_001]) {
      for (const part of [1000, 65535, 1 << 20]) {
        const input = randomBytes(n, n + part);
        const { bytes } = gzipWithModule(mod, input, part);
        expect(new Uint8Array(gunzipSync(bytes))).toEqual(input);
      }
    }
  });

  it("returns the CRC-32 of the input", () => {
    const { crc32 } = gzipWithModule(mod, new TextEncoder().encode("123456789"));
    expect(crc32).toBe(0xcbf43926);
  });

  it("compresses text (real DEFLATE, not stored)", () => {
    const text = new TextEncoder().encode("Shrinkr compresses text. ".repeat(4000));
    expect(gzipWithModule(mod, text).bytes.length).toBeLessThan(text.length / 20);
  });

  it("gives the same bytes whatever the part size", () => {
    const input = randomBytes(150_000, 9);
    expect(gzipWithModule(mod, input, 777).bytes).toEqual(gzipWithModule(mod, input, 1 << 20).bytes);
  });
});
