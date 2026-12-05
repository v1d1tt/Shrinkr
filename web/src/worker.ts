// Worker: loads the wasm module once and runs every job, so the page stays
// responsive. Input and output buffers are transferred, not copied.
import type { ShrinkrFactory, ShrinkrModule } from "./shrinkr-module.ts";
import type { FromWorker, ToWorker } from "./messages.ts";
import { gzipMaxWithModule, gzipWithModule } from "./gzip.ts";
import { shrWithModule } from "./shr.ts";
import { verifyWithModule } from "./verify.ts";
import { verifyZipWithModule, zipWithModule } from "./zip.ts";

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

function timed<T>(fn: () => T): { value: T; ms: number } {
  const start = performance.now();
  const value = fn();
  return { value, ms: performance.now() - start };
}

self.onmessage = async (event: MessageEvent<ToWorker>) => {
  const msg = event.data;
  try {
    const mod = await loadModule();
    if (msg.type === "compress") {
      const files = msg.files.map((f) => ({ name: f.name, data: new Uint8Array(f.buf), lastModified: f.lastModified }));
      const zip = timed(() => zipWithModule(mod, files, msg.mode));
      const zipBuf = zip.value.buffer as ArrayBuffer;
      const zipOut = { buf: zipBuf, ms: zip.ms, check: await verifyZipWithModule(mod, zip.value, files) };
      if (files.length !== 1) {
        reply({ type: "done", id: msg.id, zip: zipOut }, [zipBuf]);
        return;
      }
      const input = files[0].data;
      const gz = timed(() => (msg.mode === "max" ? gzipMaxWithModule(mod, input) : gzipWithModule(mod, input)));
      const shr = timed(() => shrWithModule(mod, input));
      const gzBuf = gz.value.bytes.buffer as ArrayBuffer;
      const shrBuf = shr.value.buffer as ArrayBuffer;
      reply(
        {
          type: "done",
          id: msg.id,
          gz: { buf: gzBuf, ms: gz.ms, crc32: gz.value.crc32, check: await verifyWithModule(mod, gz.value.bytes, input) },
          shr: { buf: shrBuf, ms: shr.ms, check: await verifyWithModule(mod, shr.value, input) },
          zip: zipOut,
        },
        [gzBuf, shrBuf, zipBuf],
      );
    } else {
      const start = performance.now();
      const result = await verifyWithModule(mod, new Uint8Array(msg.packed), new Uint8Array(msg.original));
      reply({ type: "verified", id: msg.id, result, ms: performance.now() - start });
    }
  } catch (err) {
    reply({ type: "error", id: msg.id, message: err instanceof Error ? err.message : String(err) });
  }
};
