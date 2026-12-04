// The WAV reader in the real wasm module. In WebAssembly size_t is 32 bits,
// so a chunk size near 4 GiB could wrap the next-chunk offset back to an
// earlier chunk and loop forever. A hang cannot be stopped from inside the
// same thread, so the call runs in a worker thread with a time limit.
import { Worker } from "node:worker_threads";
import { pathToFileURL } from "node:url";
import { join } from "node:path";
import { describe, expect, it } from "vitest";

const moduleUrl = pathToFileURL(join(import.meta.dirname, "../../build-wasm/shrinkr.mjs")).href;

// RIFF....WAVE, then a "JUNK" chunk whose size makes 20 + size wrap to 12.
function wrappingWav(): Uint8Array {
  const b = new Uint8Array(64);
  const v = new DataView(b.buffer);
  b.set([..."RIFF"].map((c) => c.charCodeAt(0)), 0);
  v.setUint32(4, 56, true);
  b.set([..."WAVE"].map((c) => c.charCodeAt(0)), 8);
  b.set([..."JUNK"].map((c) => c.charCodeAt(0)), 12);
  v.setUint32(16, 0xfffffff8, true);
  return b;
}

function wavSamplesInWorker(bytes: Uint8Array, ms: number): Promise<{ ok: number; error: string } | "timeout"> {
  const code = `
    const { parentPort, workerData } = require("node:worker_threads");
    import(workerData.url).then(async (m) => {
      const mod = await m.default();
      const p = mod._malloc(workerData.bytes.length);
      mod.HEAPU8.set(workerData.bytes, p);
      const r = mod._sh_wav_samples(p, workerData.bytes.length);
      const ok = mod._sh_res_ok(r);
      let e = mod._sh_res_error(r), s = "";
      while (mod.HEAPU8[e]) s += String.fromCharCode(mod.HEAPU8[e++]);
      parentPort.postMessage({ ok, error: s });
    });`;
  return new Promise((resolve) => {
    const w = new Worker(code, { eval: true, workerData: { url: moduleUrl, bytes } });
    const timer = setTimeout(() => {
      void w.terminate();
      resolve("timeout");
    }, ms);
    w.once("message", (m) => {
      clearTimeout(timer);
      void w.terminate();
      resolve(m);
    });
  });
}

describe("WAV reader in wasm", () => {
  it("a chunk size that wraps a 32-bit offset gives an error, not an endless loop", async () => {
    const r = await wavSamplesInWorker(wrappingWav(), 3000);
    expect(r).not.toBe("timeout");
    expect(r).toMatchObject({ ok: 0 });
  }, 10_000);
});
