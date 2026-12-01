// Load dist/chrome as an unpacked extension in Playwright's Chromium.
import { test as base, chromium, type BrowserContext } from "@playwright/test";
import { createHash } from "node:crypto";
import { realpathSync } from "node:fs";
import { join } from "node:path";

export const extensionPath = realpathSync(join(import.meta.dirname, "../dist/chrome"));

// Shrinkr has no service worker, so the id cannot be read from one. Chrome
// derives an unpacked extension's id from its absolute path: SHA-256 of the
// path, first 32 hex digits, each digit 0-f written as a letter a-p.
export function unpackedExtensionId(path: string): string {
  const hex = createHash("sha256").update(path).digest("hex").slice(0, 32);
  return [...hex].map((h) => String.fromCharCode(97 + parseInt(h, 16))).join("");
}

export const test = base.extend<{ context: BrowserContext; extensionId: string }>({
  context: async ({}, use) => {
    const context = await chromium.launchPersistentContext("", {
      channel: "chromium", // the new headless mode, which can load extensions
      acceptDownloads: true,
      args: [`--disable-extensions-except=${extensionPath}`, `--load-extension=${extensionPath}`],
    });
    await use(context);
    await context.close();
  },
  extensionId: async ({}, use) => {
    await use(unpackedExtensionId(extensionPath));
  },
});
export const expect = test.expect;
