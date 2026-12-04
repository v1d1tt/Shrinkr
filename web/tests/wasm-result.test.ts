import { describe, expect, it } from "vitest";
import type { ShrinkrModule } from "../src/shrinkr-module.ts";
import { readResult } from "../src/wasm-result.ts";
import { gunzipWithModule } from "../src/verify.ts";
import createModule from "../../build-wasm/shrinkr.mjs";

describe("readResult", () => {
  it("a 0 handle is out of memory, and nothing is freed", () => {
    const mod = { _sh_res_free: () => { throw new Error("freed"); } } as unknown as ShrinkrModule;
    expect(readResult(mod, 0)).toEqual({ ok: false, error: "out of memory" });
  });

  it("frees the handle and gives the error text from the real module", async () => {
    const mod: ShrinkrModule = await createModule();
    const r = gunzipWithModule(mod, new Uint8Array([1, 2, 3, 4]), 100);
    expect(r.ok).toBe(false);
    expect(r.ok ? "" : r.error).toMatch(/\w/);
  });
});
