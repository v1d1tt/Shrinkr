// Max mode and .shr through the real wasm module in Node.
import { gunzipSync } from "node:zlib";
import { beforeAll, describe, expect, it } from "vitest";
import { gzipMaxWithModule, gzipTrailerCrc, gzipWithModule } from "../src/gzip.ts";
import { isShr, shrWithModule, unshrWithModule } from "../src/shr.ts";
import { decodeWithModule, verifyWithModule } from "../src/verify.ts";
import type { ShrinkrModule } from "../src/shrinkr-module.ts";
import createModule from "../../build-wasm/shrinkr.mjs";

let mod: ShrinkrModule;
beforeAll(async () => {
  mod = await createModule();
});

const words = ["shrink ", "the ", "bytes ", "into ", "a ", "smaller ", "file ", "with ", "rANS. "];
// Words in a pseudo-random order (a fixed linear congruential generator).
let seed = 1;
const next = () => (seed = (seed * 1103515245 + 12345) >>> 0) >>> 16;
const text = new TextEncoder().encode(Array.from({ length: 30000 }, () => words[next() % words.length]).join(""));

describe("max mode (wasm)", () => {
  it("writes a standard .gz that zlib opens, smaller than fast mode", () => {
    const max = gzipMaxWithModule(mod, text);
    expect(Buffer.from(gunzipSync(max.bytes)).equals(Buffer.from(text))).toBe(true);
    expect(max.bytes.length).toBeLessThan(gzipWithModule(mod, text).bytes.length);
    expect(max.crc32).toBe(gzipWithModule(mod, text).crc32);
    expect(gzipTrailerCrc(max.bytes)).toBe(max.crc32);
  });
});

describe(".shr (wasm)", () => {
  it("round-trips and starts with the magic bytes", () => {
    const shr = shrWithModule(mod, text);
    expect(isShr(shr)).toBe(true);
    const back = unshrWithModule(mod, shr, text.length);
    expect(back.ok && Buffer.from(back.data).equals(Buffer.from(text))).toBe(true);
  });

  it("picks the decoder from the first bytes, not the name", async () => {
    const shr = shrWithModule(mod, text);
    expect((await verifyWithModule(mod, shr, text)).match).toBe(true);
    expect((await verifyWithModule(mod, gzipMaxWithModule(mod, text).bytes, text)).match).toBe(true);
    const r = decodeWithModule(mod, new TextEncoder().encode("plain text, long enough for a header"), 100);
    expect(r).toEqual({ ok: false, error: "not a gzip file" });
  });

  it("reports a damaged block", () => {
    const shr = shrWithModule(mod, text).slice();
    shr[6 + 4] ^= 1; // first block's CRC-32
    expect(unshrWithModule(mod, shr, text.length)).toEqual({ ok: false, error: "CRC-32 mismatch in .shr block 0" });
  });

  it("stops at the output limit", () => {
    const r = unshrWithModule(mod, shrWithModule(mod, text), text.length - 1);
    expect(r).toEqual({ ok: false, error: "output is larger than the limit" });
  });
});
