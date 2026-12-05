import { execFileSync } from "node:child_process";
import { readFileSync } from "node:fs";
import { gunzipSync, gzipSync } from "node:zlib";
import { expect, test } from "./fixtures.ts";

const sample = Buffer.from("Shrinkr end-to-end test.\n".repeat(4000)); // 100 000 bytes

test("compresses a file, checks it, and the download gunzips to the original", async ({ page, extensionId }) => {
  const errors: string[] = [];
  page.on("pageerror", (e) => errors.push(e.message));
  page.on("console", (m) => m.type() === "error" && errors.push(m.text()));

  await page.goto(`chrome-extension://${extensionId}/popup.html`);
  await expect(page.getByRole("heading", { name: "shrinkr" })).toBeVisible();

  await page.locator("#file").setInputFiles({ name: "sample.txt", mimeType: "text/plain", buffer: sample });
  await expect(page.locator("#file-name")).toHaveText("sample.txt");
  await page.getByRole("button", { name: "compress" }).click();

  await expect(page.locator("#size-facts")).toContainText("100,000 B");
  // .gz and .shr side by side; both checked against the original.
  await expect(page.locator("#gz-mode")).toHaveText("fast");
  await expect(page.locator("#gz-check")).toHaveText("MATCH");
  await expect(page.locator("#shr-check")).toHaveText("MATCH");
  await expect(page.locator("#shr-size")).toHaveText(/^[\d,]+ B$/);
  // Size bars: each bar is the result's size as a percent of the original,
  // and exactly one row (the smaller result) is marked.
  for (const key of ["gz", "shr"]) {
    const size = Number((await page.locator(`#${key}-size`).textContent())!.replace(/\D/g, ""));
    const width = await page.locator(`#${key}-bar`).evaluate((el) => (el as HTMLElement).style.width);
    expect(parseFloat(width)).toBeCloseTo((size / sample.length) * 100, 3);
  }
  await expect(page.locator(".barrow.win")).toHaveCount(1);
  await expect(page.locator("#header-facts")).toContainText("Huffman");
  await expect(page.locator("#hex b")).toHaveText(["1f", "8b", "08"]);
  // The check right after compress: our inflate decodes our output.
  await expect(page.locator("#check-verdict b")).toHaveText("MATCH");
  await expect(page.locator("#check-hash b")).toHaveText(/^[0-9a-f]{64}$/);

  const [download] = await Promise.all([page.waitForEvent("download"), page.getByRole("link", { name: "download .gz" }).click()]);
  expect(download.suggestedFilename()).toBe("sample.txt.gz");
  const gz = readFileSync(await download.path());
  expect(gz.length).toBeLessThan(sample.length / 50);
  expect(gunzipSync(gz).equals(sample)).toBe(true);

  const [shrDownload] = await Promise.all([page.waitForEvent("download"), page.getByRole("link", { name: "download .shr" }).click()]);
  expect(shrDownload.suggestedFilename()).toBe("sample.txt.shr");
  const shr = readFileSync(await shrDownload.path());
  expect([...shr.subarray(0, 6)]).toEqual([0x89, 0x53, 0x48, 0x52, 1, 20]); // magic, version, block size
  expect(shr.length).toBeLessThan(sample.length / 50);

  // The .zip of the one file: Info-ZIP's unzip opens it.
  await expect(page.locator("#zip-check")).toHaveText("MATCH");
  const [zipDownload] = await Promise.all([page.waitForEvent("download"), page.getByRole("link", { name: "download .zip" }).click()]);
  expect(zipDownload.suggestedFilename()).toBe("sample.txt.zip");
  expect(execFileSync("unzip", ["-p", await zipDownload.path(), "sample.txt"]).equals(sample)).toBe(true);

  // After a result, the left button starts a new file.
  await expect(page.getByRole("button", { name: "new file" })).toBeVisible();
  await expect(page.locator("#again-hint")).toBeVisible();
  await page.locator("#file").setInputFiles({ name: "second.txt", mimeType: "text/plain", buffer: Buffer.from("two") });
  await expect(page.locator("#file-name")).toHaveText("second.txt");
  await expect(page.getByRole("button", { name: "compress" })).toBeEnabled();
  await expect(page.locator("#result")).toBeHidden();
  expect(errors).toEqual([]);
});

test("verify tab: a gzip file from another tool matches its original, a changed original does not", async ({ page, extensionId }) => {
  await page.goto(`chrome-extension://${extensionId}/popup.html`);
  await page.getByRole("tab", { name: "verify" }).click();
  await expect(page.locator("#panel-compress")).toBeHidden();

  const gz = gzipSync(sample, { level: 9 }); // made by zlib, decoded by our inflate
  await page.locator("#file-gz").setInputFiles({ name: "sample.txt.gz", mimeType: "application/gzip", buffer: gz });
  await page.locator("#file-original").setInputFiles({ name: "sample.txt", mimeType: "text/plain", buffer: sample });
  await page.getByRole("button", { name: "verify" }).click();
  await expect(page.locator("#verify-verdict b")).toHaveText("MATCH");
  const decoded = await page.locator("#verify-hash-decoded b").textContent();
  await expect(page.locator("#verify-hash-original b")).toHaveText(decoded!);

  const changed = Buffer.from(sample);
  changed[10] ^= 1;
  await page.locator("#file-original").setInputFiles({ name: "changed.txt", mimeType: "text/plain", buffer: changed });
  await page.getByRole("button", { name: "verify" }).click();
  await expect(page.locator("#verify-verdict b")).toHaveText("NO MATCH");
  await expect(page.locator("#verify-verdict span")).toHaveText("the decoded bytes differ from the original");

  await page.locator("#file-gz").setInputFiles({ name: "notes.txt", mimeType: "text/plain", buffer: Buffer.from("not gzip at all, just text") });
  await page.getByRole("button", { name: "verify" }).click();
  await expect(page.locator("#verify-verdict span")).toHaveText("cannot decode: not a gzip file");
});

test("open in tab opens the same page in a full tab", async ({ page, context, extensionId }) => {
  await page.goto(`chrome-extension://${extensionId}/popup.html`);
  const [tab] = await Promise.all([context.waitForEvent("page"), page.getByRole("button", { name: /open in tab/ }).click()]);
  await tab.waitForLoadState();
  expect(tab.url()).toBe(`chrome-extension://${extensionId}/popup.html?view=tab`);
  await expect(tab.locator("body")).toHaveClass(/in-tab/);
  await expect(tab.getByRole("button", { name: /open in tab/ })).toBeHidden();
});

test("max mode writes a smaller .gz that gunzip opens, and the verify tab reads a .shr", async ({ page, extensionId }) => {
  // Text with many matches at many distances: max mode has room to win.
  const words = ["alpha ", "beta ", "gamma ", "delta ", "epsilon ", "zeta ", "eta ", "theta "];
  let seed = 7;
  const next = () => (seed = (seed * 1103515245 + 12345) >>> 0) >>> 16;
  const text = Buffer.from(Array.from({ length: 40000 }, () => words[next() % words.length]).join(""));

  await page.goto(`chrome-extension://${extensionId}/popup.html`);
  await page.locator("#file").setInputFiles({ name: "words.txt", mimeType: "text/plain", buffer: text });
  await page.getByRole("button", { name: "compress" }).click();
  await expect(page.locator("#gz-check")).toHaveText("MATCH");
  const fastSize = Number((await page.locator("#gz-size").textContent())!.replace(/\D/g, ""));

  await page.getByRole("radio", { name: "max" }).check();
  await expect(page.locator("#result")).toBeHidden();
  await page.getByRole("button", { name: "compress" }).click();
  await expect(page.locator("#gz-mode")).toHaveText("max");
  await expect(page.locator("#check-verdict b")).toHaveText("MATCH");
  const [download] = await Promise.all([page.waitForEvent("download"), page.getByRole("link", { name: "download .gz" }).click()]);
  const gz = readFileSync(await download.path());
  expect(gz.length).toBeLessThan(fastSize);
  expect(gunzipSync(gz).equals(text)).toBe(true);

  const [shrDownload] = await Promise.all([page.waitForEvent("download"), page.getByRole("link", { name: "download .shr" }).click()]);
  const shr = readFileSync(await shrDownload.path());
  await page.getByRole("tab", { name: "verify" }).click();
  await page.locator("#file-gz").setInputFiles({ name: "words.txt.shr", mimeType: "application/octet-stream", buffer: shr });
  await page.locator("#file-original").setInputFiles({ name: "words.txt", mimeType: "text/plain", buffer: text });
  await page.getByRole("button", { name: "verify" }).click();
  await expect(page.locator("#verify-verdict b")).toHaveText("MATCH");
});

test("max mode on a large file moves to a tab and runs there (D7)", async ({ page, context, extensionId }) => {
  const big = Buffer.alloc(3 * 1024 * 1024);
  for (let i = 0; i < big.length; i++) big[i] = 97 + ((i * 7) % 13) + ((i >> 12) % 3);
  await page.goto(`chrome-extension://${extensionId}/popup.html`);
  await page.locator("#file").setInputFiles({ name: "big.bin", mimeType: "application/octet-stream", buffer: big });
  await page.getByRole("radio", { name: "max" }).check();
  const [tab] = await Promise.all([context.waitForEvent("page"), page.getByRole("button", { name: "compress" }).click()]);
  await tab.waitForLoadState();
  expect(tab.url()).toBe(`chrome-extension://${extensionId}/popup.html?view=tab&job=handoff`);
  await expect(tab.locator("#file-name")).toHaveText("big.bin");
  await expect(tab.getByRole("radio", { name: "max" })).toBeChecked();
  await expect(tab.locator("#check-verdict b")).toHaveText("MATCH", { timeout: 60_000 });
  await expect(tab.locator("#gz-mode")).toHaveText("max");
});

test("several files go into one .zip that unzip opens", async ({ page, extensionId }) => {
  const errors: string[] = [];
  page.on("pageerror", (e) => errors.push(e.message));
  const files = [
    { name: "a.txt", mimeType: "text/plain", buffer: sample },
    { name: "b.txt", mimeType: "text/plain", buffer: Buffer.from("second file\n".repeat(500)) },
    { name: "noise.bin", mimeType: "application/octet-stream", buffer: Buffer.from(Array.from({ length: 4000 }, (_, i) => (i * 2654435761) >>> 24)) },
  ];
  await page.goto(`chrome-extension://${extensionId}/popup.html`);
  await page.locator("#file").setInputFiles(files);
  await expect(page.locator("#file-name")).toHaveText("3 files");
  await page.getByRole("button", { name: "compress" }).click();

  await expect(page.locator("#check-verdict b")).toHaveText("MATCH");
  await expect(page.locator("#check-verdict span")).toHaveText("all 3 files decode to the originals");
  await expect(page.locator("#zip-check")).toHaveText("MATCH");
  // Only the .zip: .gz and .shr hold one file each.
  await expect(page.locator("#gz-row")).toBeHidden();
  await expect(page.locator("#shr-row")).toBeHidden();
  await expect(page.getByRole("link", { name: "download .gz" })).toBeHidden();
  await expect(page.locator("#zip-row")).toHaveClass(/win/);
  await expect(page.locator("#file-list")).toContainText("noise.bin");

  const [download] = await Promise.all([page.waitForEvent("download"), page.getByRole("link", { name: "download .zip" }).click()]);
  expect(download.suggestedFilename()).toBe("shrinkr.zip");
  const path = await download.path();
  execFileSync("unzip", ["-t", path]);
  for (const f of files) expect(execFileSync("unzip", ["-p", path, f.name]).equals(f.buffer)).toBe(true);
  expect(errors).toEqual([]);
});
