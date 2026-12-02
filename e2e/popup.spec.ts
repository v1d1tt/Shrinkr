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
