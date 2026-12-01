import { readFileSync } from "node:fs";
import { gunzipSync } from "node:zlib";
import { expect, test } from "./fixtures.ts";

const sample = Buffer.from("Shrinkr end-to-end test.\n".repeat(4000)); // 100 000 bytes, two stored blocks

test("compresses a file in the popup and the download gunzips to the original", async ({ page, extensionId }) => {
  const errors: string[] = [];
  page.on("pageerror", (e) => errors.push(e.message));
  page.on("console", (m) => m.type() === "error" && errors.push(m.text()));

  await page.goto(`chrome-extension://${extensionId}/popup.html`);
  await expect(page.getByRole("heading", { name: "shrinkr" })).toBeVisible();

  await page.locator("#file").setInputFiles({ name: "sample.txt", mimeType: "text/plain", buffer: sample });
  await expect(page.locator("#file-name")).toHaveText("sample.txt");
  await page.getByRole("button", { name: "compress" }).click();

  await expect(page.locator("#size-facts")).toContainText("100,000 B");
  await expect(page.locator("#header-facts")).toContainText("stored (no compression)");
  await expect(page.locator("#hex b")).toHaveText(["1f", "8b", "08"]);

  const [download] = await Promise.all([page.waitForEvent("download"), page.getByRole("link", { name: "download .gz" }).click()]);
  expect(download.suggestedFilename()).toBe("sample.txt.gz");
  const gz = readFileSync(await download.path());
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

test("open in tab opens the same page in a full tab", async ({ page, context, extensionId }) => {
  await page.goto(`chrome-extension://${extensionId}/popup.html`);
  const [tab] = await Promise.all([context.waitForEvent("page"), page.getByRole("button", { name: /open in tab/ }).click()]);
  await tab.waitForLoadState();
  expect(tab.url()).toBe(`chrome-extension://${extensionId}/popup.html?view=tab`);
  await expect(tab.locator("body")).toHaveClass(/in-tab/);
  await expect(tab.getByRole("button", { name: /open in tab/ })).toBeHidden();
});
