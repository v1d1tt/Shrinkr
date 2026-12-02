// Verify flow against the real wasm module in Node.
import { gzipSync } from "node:zlib";
import { createHash } from "node:crypto";
import { beforeAll, describe, expect, it } from "vitest";
import { gzipWithModule } from "../src/gzip.ts";
import { gunzipWithModule, sha256Hex, verifyWithModule } from "../src/verify.ts";
import type { ShrinkrModule } from "../src/shrinkr-module.ts";
import createModule from "../../build-wasm/shrinkr.mjs";

let mod: ShrinkrModule;
beforeAll(async () => {
  mod = await createModule();
});

const text = new TextEncoder().encode("Verify me. ".repeat(5000));

describe("verify (our inflate in wasm)", () => {
  it("matches our own output", async () => {
    const r = await verifyWithModule(mod, gzipWithModule(mod, text).bytes, text);
    expect(r).toMatchObject({ match: true, decodedSize: text.length, originalSize: text.length });
    expect(r.decodedSha256).toBe(createHash("sha256").update(text).digest("hex"));
  });

  it("matches zlib's output at every level", async () => {
    for (let level = 0; level <= 9; level++) {
      expect((await verifyWithModule(mod, gzipSync(text, { level }), text)).match).toBe(true);
    }
  });

  it("reports a different original", async () => {
    const other = text.slice();
    other[100] ^= 1;
    const r = await verifyWithModule(mod, gzipWithModule(mod, text).bytes, other);
    expect(r.match).toBe(false);
    expect(r.error).toBeUndefined();
    expect(r.decodedSha256).not.toBe(r.originalSha256);
  });

  it("stops early when the .gz decodes to more than the original", async () => {
    const big = new Uint8Array(10_000_000);
    const r = await verifyWithModule(mod, gzipSync(big), new Uint8Array(10));
    expect(r).toMatchObject({ match: false, error: "decodes to more bytes than the original" });
  });

  it("reports a damaged file", async () => {
    const gz = gzipWithModule(mod, text).bytes;
    gz[gz.length - 8] ^= 0xff;
    expect((await verifyWithModule(mod, gz, text)).error).toBe("CRC-32 does not match");
    expect(gunzipWithModule(mod, new Uint8Array([1, 2, 3]), 100)).toEqual({ ok: false, error: "too short for a gzip member" });
  });

  it("hashes like Node", async () => {
    expect(await sha256Hex(new Uint8Array())).toBe("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  });
});
