// The image jobs through the real wasm module in Node (PNG input; the
// browser's own decoder is tested end to end with Playwright).
import { beforeAll, describe, expect, it } from "vitest";
import { isJpeg, isPng, jpegEncode, type ImageModule, pngDecode, pngSame, quality } from "../src/image.ts";
import { imageNeedsTab, runImageJob } from "../src/image-job.ts";
import createModule from "../../build-wasm/shrinkr.mjs";
import { nodePng, photoRgba } from "./png-node.ts";

let mod: ImageModule;
beforeAll(async () => {
  mod = (await createModule()) as ImageModule;
});

const W = 96;
const H = 64;
const rgba = photoRgba(W, H);
const input = nodePng(W, H, rgba);

describe("PNG (wasm)", () => {
  it("our reader decodes a PNG that Node's zlib wrote", () => {
    const px = pngDecode(mod, input);
    expect([px.width, px.height]).toEqual([W, H]);
    expect(Buffer.from(px.rgba).equals(Buffer.from(rgba))).toBe(true);
  });

  it("lossless: smaller, the same pixels, alpha dropped", async () => {
    const o = await runImageJob(mod, input, { kind: "png" });
    expect(isPng(o.bytes)).toBe(true);
    expect(o.bytes.length).toBeLessThan(input.length);
    expect(o.same).toBe(2);
    expect(o.png?.colorType).toBe(2); // opaque: RGB, no alpha channel
    expect(Buffer.from(pngDecode(mod, o.bytes).rgba).equals(Buffer.from(rgba))).toBe(true);
  });

  it("lossless with transparent pixels: match, hidden colour dropped", async () => {
    const withAlpha = photoRgba(W, H, true);
    const o = await runImageJob(mod, nodePng(W, H, withAlpha), { kind: "png" });
    expect(o.same).toBe(1);
  });

  it("lossy: a palette PNG with scores", async () => {
    const o = await runImageJob(mod, input, { kind: "png-lossy", colors: 32, dither: true });
    expect(o.png?.colorType).toBe(3);
    expect(o.png?.palette).toBeLessThanOrEqual(32);
    expect(o.ssim).toBeGreaterThan(0.6);
    expect(o.psnr).toBeGreaterThan(25);
    expect(o.same).toBeUndefined();
  });

  it("reports a damaged PNG", async () => {
    const bad = input.slice();
    bad[30] ^= 0xff;
    await expect(runImageJob(mod, bad, { kind: "png" })).rejects.toThrow("chunk CRC-32 does not match");
    expect(() => pngSame(mod, bad, input)).toThrow("original: chunk CRC-32 does not match");
  });
});

describe("JPEG (wasm)", () => {
  it("encodes at a quality", async () => {
    const o = await runImageJob(mod, input, { kind: "jpeg", target: { by: "quality", value: 80 } });
    expect(isJpeg(o.bytes)).toBe(true);
    expect(o.jpeg?.quality).toBe(80);
    expect(o.ssim).toBeGreaterThan(0.9);
    expect(o.checkedBy).toBe("our encoder");
  });

  it("lands within 5 % under a size target", () => {
    const px = pngDecode(mod, input);
    const full = jpegEncode(mod, px, { by: "quality", value: 95 }).bytes.length;
    const target = Math.round(full * 0.4);
    const o = jpegEncode(mod, px, { by: "size", bytes: target });
    expect(o.reached).toBe(true);
    expect(o.bytes.length).toBeLessThanOrEqual(target);
    expect(o.bytes.length).toBeGreaterThanOrEqual(target * 0.95);
  });

  it("reaches an SSIM target", () => {
    const px = pngDecode(mod, input);
    const o = jpegEncode(mod, px, { by: "ssim", value: 0.95 });
    expect(o.ssim).toBeGreaterThanOrEqual(0.95);
    expect(o.ssim).toBeLessThan(0.95 * 1.05);
  });

  it("scores identical images as exact", () => {
    const px = pngDecode(mod, input);
    expect(quality(mod, px, px)).toEqual({ ssim: 1, psnr: Infinity });
  });
});

describe("which image jobs move to a tab", () => {
  it("large lossless and target jobs only", () => {
    const big = 2 * 1024 * 1024;
    expect(imageNeedsTab({ kind: "png" }, big, false)).toBe(true);
    expect(imageNeedsTab({ kind: "png" }, big, true)).toBe(false);
    expect(imageNeedsTab({ kind: "png" }, 1000, false)).toBe(false);
    expect(imageNeedsTab({ kind: "jpeg", target: { by: "quality", value: 75 } }, big, false)).toBe(false);
    expect(imageNeedsTab({ kind: "jpeg", target: { by: "size", bytes: 1e5 } }, big, false)).toBe(true);
  });
});
