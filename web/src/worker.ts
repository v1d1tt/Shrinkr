// Worker: loads the wasm module once and runs every job, so the page stays
// responsive. The input and output buffers are transferred, not copied.
import type { ShrinkrFactory, ShrinkrModule } from "./shrinkr-module.ts";
import type { FromWorker, ToWorker } from "./messages.ts";
import { gzipWithModule } from "./gzip.ts";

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
  const { id, buf } = event.data;
  try {
    const mod = await loadModule();
    const start = performance.now();
    const result = gzipWithModule(mod, new Uint8Array(buf));
    const ms = performance.now() - start;
    const out = result.bytes.buffer as ArrayBuffer;
    reply({ type: "done", id, buf: out, crc32: result.crc32, ms }, [out]);
  } catch (err) {
    reply({ type: "error", id, message: err instanceof Error ? err.message : String(err) });
  }
};
