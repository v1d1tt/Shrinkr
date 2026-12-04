// The image tab in the real Chrome build: our PNG writer, our JPEG
// encoder, and the browser's own decoder as the independent check.
import { readFileSync } from "node:fs";
import { inflateSync } from "node:zlib";
import { nodePng, photoRgba } from "../web/tests/png-node.ts";
import { expect, test } from "./fixtures.ts";

const W = 200;
const H = 150;
const rgba = photoRgba(W, H);
const png = Buffer.from(nodePng(W, H, rgba));

// Read back the pixels of a PNG with Node's zlib (filter types 0-4), as a
// decoder independent of ours. Handles 8-bit RGB and RGBA.
function nodeDecodeRgb(file: Buffer): { w: number; h: number; ch: number; px: Buffer } {
  const w = file.readUInt32BE(16), h = file.readUInt32BE(20), ct = file[25];
  expect(file[24]).toBe(8);
  const ch = ct === 6 ? 4 : 3;
  const idat: Buffer[] = [];
  for (let at = 8; at < file.length; ) {
    const len = file.readUInt32BE(at);
    if (file.toString("latin1", at + 4, at + 8) === "IDAT") idat.push(file.subarray(at + 8, at + 8 + len));
    at += 12 + len;
  }
  const raw = inflateSync(Buffer.concat(idat));
  const stride = w * ch;
  const px = Buffer.alloc(h * stride);
  for (let y = 0; y < h; y++) {
    const type = raw[y * (stride + 1)];
    for (let i = 0; i < stride; i++) {
      const a = i >= ch ? px[y * stride + i - ch] : 0;
      const b = y > 0 ? px[(y - 1) * stride + i] : 0;
      const c = y > 0 && i >= ch ? px[(y - 1) * stride + i - ch] : 0;
      const p = a + b - c;
      const pred = [0, a, b, (a + b) >> 1,
        Math.abs(p - a) <= Math.abs(p - b) && Math.abs(p - a) <= Math.abs(p - c) ? a : Math.abs(p - b) <= Math.abs(p - c) ? b : c][type];
      px[y * stride + i] = (raw[y * (stride + 1) + 1 + i] + pred) & 0xff;
    }
  }
  return { w, h, ch, px };
}

test("image tab: lossless PNG keeps every pixel, JPEG meets a size target", async ({ page, extensionId }) => {
  const errors: string[] = [];
  page.on("pageerror", (e) => errors.push(e.message));
  page.on("console", (m) => m.type() === "error" && errors.push(m.text()));

  await page.goto(`chrome-extension://${extensionId}/popup.html`);
  await page.getByRole("tab", { name: "image" }).click();
  await page.locator("#file-image").setInputFiles({ name: "photo.png", mimeType: "image/png", buffer: png });
  await expect(page.locator("#image-name")).toHaveText("photo.png");

  // Lossless PNG.
  await page.locator("#panel-image").getByRole("button", { name: "compress" }).click();
  await expect(page.locator("#image-verdict b")).toHaveText("MATCH", { timeout: 30_000 });
  await expect(page.locator("#image-facts")).toContainText("Stored as");
  await expect(page.locator("#image-facts")).toContainText("RGB, 8 bits");
  const [pngDl] = await Promise.all([page.waitForEvent("download"), page.getByRole("link", { name: "download the image" }).click()]);
  expect(pngDl.suggestedFilename()).toBe("photo.shrinkr.png");
  const ours = readFileSync(await pngDl.path());
  expect(ours.length).toBeLessThan(png.length);
  const back = nodeDecodeRgb(ours);
  expect([back.w, back.h, back.ch]).toEqual([W, H, 3]);
  for (let i = 0; i < W * H; i++) {
    for (let c = 0; c < 3; c++) if (back.px[i * 3 + c] !== rgba[i * 4 + c]) throw new Error(`pixel ${i} differs`);
  }

  // JPEG at most 8 kB: within 5 %, scored on the browser's decode.
  await page.getByRole("radio", { name: "jpeg" }).check();
  await expect(page.locator("#image-result")).toBeHidden();
  await page.locator("#image-target").selectOption("size");
  await page.locator("#image-slider").fill("8");
  await expect(page.locator("#image-value")).toHaveText("8 kB");
  await page.locator("#panel-image").getByRole("button", { name: "compress" }).click();
  await expect(page.locator("#image-verdict span")).toHaveText("SSIM against the original, decoded by the browser", { timeout: 30_000 });
  await expect(page.locator("#image-facts")).toContainText("at most 8,000 B, reached");
  const [jpgDl] = await Promise.all([page.waitForEvent("download"), page.getByRole("link", { name: "download the image" }).click()]);
  expect(jpgDl.suggestedFilename()).toBe("photo.shrinkr.jpg");
  const jpg = readFileSync(await jpgDl.path());
  expect([...jpg.subarray(0, 3)]).toEqual([0xff, 0xd8, 0xff]);
  expect(jpg.length).toBeLessThanOrEqual(8000);
  expect(jpg.length).toBeGreaterThanOrEqual(7600);
  const ssim = Number(await page.locator("#image-verdict b").textContent());
  expect(ssim).toBeGreaterThan(0.5);

  // The JPEG as input: the browser decodes it, our quantizer makes a PNG.
  await page.locator("#file-image").setInputFiles({ name: "photo.jpg", mimeType: "image/jpeg", buffer: jpg });
  await page.getByRole("radio", { name: "png lossy" }).check();
  await page.locator("#image-slider").fill("64");
  await page.locator("#panel-image").getByRole("button", { name: "compress" }).click();
  await expect(page.locator("#image-verdict span")).toHaveText("SSIM against the original, decoded by our PNG reader", { timeout: 30_000 });
  await expect(page.locator("#image-facts")).toContainText("Original");
  await expect(page.locator("#image-facts")).toContainText("JPEG");
  await expect(page.locator("#image-facts")).toContainText(/palette of \d+, [48] bits/);
  expect(errors).toEqual([]);
});

test("a large lossless PNG job moves to a tab and runs there (D7)", async ({ page, context, extensionId }) => {
  // Random pixels do not compress: the file stays over the 1 MiB popup limit.
  const w = 640, h = 480;
  const noise = new Uint8Array(w * h * 4);
  let seed = 3;
  for (let i = 0; i < noise.length; i++) noise[i] = (seed = (Math.imul(seed, 1103515245) + 12345) >>> 0) >>> 24;
  const big = Buffer.from(nodePng(w, h, noise));
  expect(big.length).toBeGreaterThan(1024 * 1024);
  await page.goto(`chrome-extension://${extensionId}/popup.html`);
  await page.getByRole("tab", { name: "image" }).click();
  await page.locator("#file-image").setInputFiles({ name: "noise.png", mimeType: "image/png", buffer: big });
  const [tab] = await Promise.all([context.waitForEvent("page"), page.locator("#panel-image").getByRole("button", { name: "compress" }).click()]);
  await tab.waitForLoadState();
  expect(tab.url()).toBe(`chrome-extension://${extensionId}/popup.html?view=tab&job=image-handoff#image`);
  await expect(tab.locator("#panel-image")).toBeVisible();
  await expect(tab.locator("#image-name")).toHaveText("noise.png");
  await expect(tab.locator("#image-verdict b")).toHaveText("MATCH", { timeout: 60_000 });
});
