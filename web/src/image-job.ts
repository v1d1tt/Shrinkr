// One image job, from the picked file to the result and its check. No DOM:
// the browser's decoder comes in as a function, so Vitest runs this in
// Node with PNG input.
import {
  type ImageModule,
  type ImageTarget,
  isJpeg,
  isPng,
  jpegEncode,
  type PngFacts,
  pngDecode,
  pngEncode,
  pngLossy,
  pngOptimize,
  pngSame,
  type Pixels,
  quality,
  samePixels,
} from "./image.ts";

export type ImageJob =
  | { kind: "png" }
  | { kind: "png-lossy"; colors: number; dither: boolean }
  | { kind: "jpeg"; target: ImageTarget };
export type ImageKind = ImageJob["kind"];

// Decodes a file that is not a PNG (JPEG, WebP, GIF, ...): in the worker,
// createImageBitmap + OffscreenCanvas.
export type BrowserDecode = (file: Uint8Array) => Promise<Pixels>;

export interface ImageOutcome {
  kind: ImageKind;
  bytes: Uint8Array;
  ext: ".png" | ".jpg";
  width: number;
  height: number;
  inputFormat: "PNG" | "JPEG" | "image";
  png?: PngFacts;
  colorsIn?: number;
  jpeg?: { quality: number; reached: boolean; encodes: number };
  ssim?: number;
  psnr?: number;
  // Lossless: 2 = same pixels, 1 = same except the hidden colour of fully
  // transparent pixels, 0 = different. Lossy: undefined (scores instead).
  same?: 0 | 1 | 2;
  checkedBy: "our PNG reader" | "the browser" | "our encoder";
}

export async function runImageJob(
  mod: ImageModule,
  input: Uint8Array,
  job: ImageJob,
  browserDecode?: BrowserDecode,
): Promise<ImageOutcome> {
  const png = isPng(input);
  const inputFormat = png ? "PNG" : isJpeg(input) ? "JPEG" : "image";
  const decodeInput = async (): Promise<Pixels> => {
    if (png) return pngDecode(mod, input);
    if (!browserDecode) throw new Error("only PNG input can be read here");
    return browserDecode(input);
  };
  const px = await decodeInput();
  const base = { kind: job.kind, width: px.width, height: px.height, inputFormat } as const;

  if (job.kind === "png") {
    // A PNG input goes to C++ as it is, so 16-bit samples stay 16-bit.
    const out = png ? pngOptimize(mod, input) : pngEncode(mod, px);
    const same = png ? pngSame(mod, input, out.bytes) : samePixels(px, pngDecode(mod, out.bytes));
    return { ...base, bytes: out.bytes, ext: ".png", png: out.png, same, checkedBy: "our PNG reader" };
  }
  if (job.kind === "png-lossy") {
    const out = pngLossy(mod, px, job.colors, job.dither);
    const scores = quality(mod, px, pngDecode(mod, out.bytes)); // the written file, decoded again
    return { ...base, bytes: out.bytes, ext: ".png", png: out.png, colorsIn: out.colorsIn, ...scores, checkedBy: "our PNG reader" };
  }
  const out = jpegEncode(mod, px, job.target);
  const jpeg = { quality: out.quality, reached: out.reached, encodes: out.encodes };
  if (browserDecode) {
    // The scores of the file as the browser shows it: an independent decoder.
    const scores = quality(mod, px, await browserDecode(out.bytes));
    return { ...base, bytes: out.bytes, ext: ".jpg", jpeg, ...scores, checkedBy: "the browser" };
  }
  return { ...base, bytes: out.bytes, ext: ".jpg", jpeg, ssim: out.ssim, psnr: out.psnr, checkedBy: "our encoder" };
}

// Image jobs that can take more than a few seconds start in a tab (PRD
// decision D7): lossless PNG tries 16 encodings and runs max mode, and a
// JPEG target encodes up to 17 times.
export const IMAGE_POPUP_LIMIT = 1024 * 1024;

export function imageNeedsTab(job: ImageJob, size: number, inTab: boolean): boolean {
  if (inTab) return false;
  if (job.kind === "png") return size > IMAGE_POPUP_LIMIT;
  if (job.kind === "jpeg" && job.target.by !== "quality") return size > IMAGE_POPUP_LIMIT;
  return size > 4 * IMAGE_POPUP_LIMIT;
}
