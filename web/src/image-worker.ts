// Image worker: its own copy of the wasm module, so image jobs never wait
// for a .gz job and the page stays responsive. PNG input is read by our
// C++ PNG reader; other formats (JPEG, WebP, GIF) by the browser.
import type { ImageModule, Pixels } from "./image.ts";
import { runImageJob } from "./image-job.ts";
import type { FromImageWorker, ToImageWorker } from "./image-messages.ts";
import type { ShrinkrFactory } from "./shrinkr-module.ts";

let modulePromise: Promise<ImageModule> | undefined;

function loadModule(): Promise<ImageModule> {
  // shrinkr.mjs sits next to this file in the build (see scripts/build.ts).
  modulePromise ??= import("./shrinkr.mjs").then(
    async (m: { default: ShrinkrFactory }) => (await m.default()) as ImageModule,
  );
  return modulePromise;
}

// The browser's decoder. No colour conversion and no premultiplied alpha,
// so the pixels are the file's own values.
async function browserDecode(file: Uint8Array): Promise<Pixels> {
  let bitmap: ImageBitmap;
  try {
    bitmap = await createImageBitmap(new Blob([file as Uint8Array<ArrayBuffer>]), {
      premultiplyAlpha: "none",
      colorSpaceConversion: "none",
    });
  } catch {
    throw new Error("this browser cannot decode the file as an image");
  }
  const canvas = new OffscreenCanvas(bitmap.width, bitmap.height);
  const ctx = canvas.getContext("2d");
  if (!ctx) throw new Error("no 2D canvas in this worker");
  ctx.drawImage(bitmap, 0, 0);
  bitmap.close();
  const data = ctx.getImageData(0, 0, canvas.width, canvas.height).data;
  return { width: canvas.width, height: canvas.height, rgba: new Uint8Array(data.buffer, data.byteOffset, data.length) };
}

function reply(msg: FromImageWorker, transfer: Transferable[] = []): void {
  self.postMessage(msg, { transfer });
}

self.onmessage = async (event: MessageEvent<ToImageWorker>) => {
  const msg = event.data;
  try {
    const mod = await loadModule();
    const start = performance.now();
    const outcome = await runImageJob(mod, new Uint8Array(msg.buf), msg.job, browserDecode);
    const ms = performance.now() - start;
    reply({ type: "image-done", id: msg.id, outcome, ms }, [outcome.bytes.buffer as ArrayBuffer]);
  } catch (err) {
    reply({ type: "error", id: msg.id, message: err instanceof Error ? err.message : String(err) });
  }
};
