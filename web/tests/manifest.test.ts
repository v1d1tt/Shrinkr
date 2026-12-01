import { readFileSync } from "node:fs";
import { join } from "node:path";
import { describe, expect, it } from "vitest";
import { BROWSERS, mergeManifest } from "../../scripts/manifest.ts";

const dir = join(import.meta.dirname, "../manifests");
const read = (name: string) => JSON.parse(readFileSync(join(dir, `${name}.json`), "utf8"));
const manifestFor = (b: string) => mergeManifest(read("base"), read(b)) as Record<string, any>;

describe("mergeManifest", () => {
  it("merges objects key by key and replaces other values", () => {
    expect(mergeManifest({ a: { x: 1, y: 2 }, b: [1] }, { a: { y: 3 }, b: [2], c: true })).toEqual({
      a: { x: 1, y: 3 },
      b: [2],
      c: true,
    });
  });
});

describe.each(BROWSERS)("%s manifest", (browser) => {
  const m = manifestFor(browser);

  it("asks for no permissions", () => {
    expect(m.permissions).toBeUndefined();
    expect(m.host_permissions).toBeUndefined();
    expect(m.optional_permissions).toBeUndefined();
  });

  it("allows only own scripts and wasm", () => {
    expect(m.manifest_version).toBe(3);
    expect(m.content_security_policy.extension_pages).toMatch(/^script-src 'self' 'wasm-unsafe-eval';/);
  });

  it("opens the popup page", () => {
    expect(m.action.default_popup).toBe("popup.html");
  });
});

describe("firefox manifest", () => {
  it("has a gecko id and declares no data collection", () => {
    const gecko = manifestFor("firefox").browser_specific_settings.gecko;
    expect(gecko.id).toMatch(/^[a-zA-Z0-9-._]*@[a-zA-Z0-9-._]+$/);
    expect(gecko.data_collection_permissions).toEqual({ required: ["none"] });
  });

  it("only firefox carries gecko settings", () => {
    for (const b of BROWSERS.filter((x) => x !== "firefox")) {
      expect(manifestFor(b).browser_specific_settings).toBeUndefined();
    }
  });
});

describe("feature flags", () => {
  const flagsFor = (b: string) => JSON.parse(readFileSync(join(import.meta.dirname, "../flags", `${b}.json`), "utf8"));

  it("every browser has a flag file with the same keys", () => {
    for (const b of BROWSERS) expect(Object.keys(flagsFor(b))).toEqual(["alwaysTab"]);
  });

  it("only Safari always opens the tab (its popup cannot download)", () => {
    expect(BROWSERS.filter((b) => flagsFor(b).alwaysTab)).toEqual(["safari"]);
  });
});
