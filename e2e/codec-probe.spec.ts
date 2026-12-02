import { expect, test } from "./fixtures.ts";

// The codec check page runs in the page and in a worker and prints one line per check.
test("codec check page reports WebCodecs results in the page and in a worker", async ({ page, extensionId }) => {
  await page.goto(`chrome-extension://${extensionId}/codec-probe.html`);
  await expect(page.locator("#out")).toContainText("done", { timeout: 60_000 });
  const text = await page.locator("#out").textContent();
  console.log(text);
  expect(text).toContain("OK   VideoEncoder: present");
});
