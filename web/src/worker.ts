// Worker: loads the wasm module once and runs every job, so the page stays
// responsive. Input and output buffers are transferred, not copied.
import type { ShrinkrFactory, ShrinkrModule } from "./shrinkr-module.ts";
import type { FromWorker, ToWorker } from "./messages.ts";
import { gzipWithModule } from "./gzip.ts";
import { verifyWithModule } from "./verify.ts";

let modulePromise: Promise<ShrinkrModule> | undefined;

function loadModule(): Promise<ShrinkrModule> {
  // shrinkr.mjs sits next to worker.js in the build; esbuild keeps this
  // import as it is (see scripts/build.ts).
  modulePromise ??= import("./shrinkr.mjs").then((m: { default: ShrinkrFactory }) => m.default());
  return modulePromise;
}

function reply(msg: FromWorker, transfer: Transferable[] = []): void {
  self.postMessage(msg, { transfer });
}

self.onmessage = async (event: MessageEvent<ToWorker>) => {
  const msg = event.data;
  try {
    const mod = await loadModule();
    const start = performance.now();
    if (msg.type === "gzip") {
      const input = new Uint8Array(msg.buf);
      const result = gzipWithModule(mod, input);
      const ms = performance.now() - start;
      const check = await verifyWithModule(mod, result.bytes, input);
      const out = result.bytes.buffer as ArrayBuffer;
      reply({ type: "done", id: msg.id, buf: out, crc32: result.crc32, ms, check }, [out]);
    } else {
      const result = await verifyWithModule(mod, new Uint8Array(msg.gz), new Uint8Array(msg.original));
      reply({ type: "verified", id: msg.id, result, ms: performance.now() - start });
    }
  } catch (err) {
    reply({ type: "error", id: msg.id, message: err instanceof Error ? err.message : String(err) });
  }
};
