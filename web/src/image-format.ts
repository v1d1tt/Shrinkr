// Text for the image tab: labelled lines, the verdict and the slider.
// No DOM here, so Vitest tests it.
import { formatBytes, formatMs, formatRatio, type HeaderFact, type Verdict } from "./format.ts";
import type { ImageTarget, PngFacts } from "./image.ts";
import type { ImageKind, ImageOutcome } from "./image-job.ts";

// The order of FilterStrategy in core/include/shrinkr/png.hpp.
const STRATEGIES = ["none", "sub", "up", "average", "paeth", "minimum sum", "minimum entropy", "brute force"];

export const KIND_NAMES: Record<ImageKind, string> = { png: "PNG", "png-lossy": "PNG lossy", jpeg: "JPEG" };

export function describeStorage(p: PngFacts): string {
  const bits = `${p.bitDepth} bit${p.bitDepth === 1 ? "" : "s"}`;
  switch (p.colorType) {
    case 3:
      return `palette of ${p.palette}, ${bits}`;
    case 0:
      return p.key ? `gray + key colour, ${bits}` : `gray, ${bits}`;
    case 4:
      return `gray + alpha, ${bits}`;
    case 2:
      return p.key ? `RGB + key colour, ${bits}` : `RGB, ${bits}`;
    default:
      return `RGBA, ${bits}`;
  }
}

export function strategyName(i: number): string {
  return STRATEGIES[i] ?? "unknown";
}

export function formatSsim(v: number): string {
  return v.toFixed(4);
}

export function formatPsnr(v: number): string {
  return Number.isFinite(v) ? `${v.toFixed(2)} dB` : "exact";
}

export function describeTarget(t: ImageTarget): string {
  if (t.by === "quality") return `quality ${t.value}`;
  if (t.by === "size") return `at most ${formatBytes(t.bytes)}`;
  return `SSIM at least ${formatSsim(t.value)}`;
}

export function imageFacts(o: ImageOutcome, originalSize: number, ms: number, target?: ImageTarget): HeaderFact[] {
  const facts: HeaderFact[] = [
    { label: "Original", value: `${formatBytes(originalSize)} ${o.inputFormat}` },
    { label: KIND_NAMES[o.kind], value: formatBytes(o.bytes.length) },
    { label: "Ratio", value: formatRatio(originalSize, o.bytes.length) },
  ];
  if (o.png) facts.push({ label: "Stored as", value: describeStorage(o.png) });
  if (o.png) facts.push({ label: "Row filters", value: strategyName(o.png.strategy) });
  if (o.colorsIn !== undefined) facts.push({ label: "Colours in", value: o.colorsIn.toLocaleString("en-US") });
  if (o.jpeg && target) {
    facts.push({ label: "Target", value: `${describeTarget(target)}, ${o.jpeg.reached ? "reached" : "not reachable"}` });
  }
  if (o.jpeg) facts.push({ label: "Quality used", value: o.jpeg.quality.toFixed(1) });
  if (o.jpeg && target && target.by !== "quality") facts.push({ label: "Encodes", value: String(o.jpeg.encodes) });
  if (o.ssim !== undefined) facts.push({ label: "SSIM", value: formatSsim(o.ssim) });
  if (o.psnr !== undefined) facts.push({ label: "PSNR", value: formatPsnr(o.psnr) });
  facts.push({ label: "Pixels", value: `${o.width} x ${o.height}` });
  facts.push({ label: "Time", value: formatMs(ms) });
  return facts;
}

// Lossless: MATCH or NO MATCH. Lossy: the SSIM as the big number.
export function imageVerdict(o: ImageOutcome): Verdict & { bad: boolean } {
  if (o.same !== undefined) {
    if (o.same === 0) return { word: "NO MATCH", detail: "the decoded pixels differ from the original", bad: true };
    const detail =
      o.same === 2
        ? "decoded pixels equal the original"
        : "pixels equal the original; fully transparent pixels lost their hidden colour";
    return { word: "MATCH", detail, bad: false };
  }
  const by = o.checkedBy === "the browser" ? "decoded by the browser" : "decoded by our PNG reader";
  return { word: formatSsim(o.ssim ?? 0), detail: `SSIM against the original, ${by}`, bad: false };
}

// The slider of the setting line: its range and how its value reads.
export interface SliderSpec {
  label: string;
  min: number;
  max: number;
  step: number;
  value: number;
  text(v: number): string;
}

export function sliderSpec(setting: "colors" | ImageTarget["by"], originalSize: number): SliderSpec {
  switch (setting) {
    case "colors":
      return { label: "colours", min: 2, max: 256, step: 1, value: 256, text: (v) => String(v) };
    case "quality":
      return { label: "quality", min: 1, max: 100, step: 1, value: 75, text: (v) => String(v) };
    case "ssim":
      return { label: "SSIM at least", min: 0.8, max: 0.999, step: 0.001, value: 0.98, text: (v) => v.toFixed(3) };
    case "size": {
      // kB (1000 bytes), up to the original size.
      const max = Math.max(2, Math.ceil(originalSize / 1000));
      const value = Math.max(1, Math.round(max / 4));
      return { label: "at most", min: 1, max, step: 1, value, text: (v) => `${v.toLocaleString("en-US")} kB` };
    }
  }
}

export function targetFrom(by: ImageTarget["by"], v: number): ImageTarget {
  if (by === "size") return { by, bytes: v * 1000 };
  return { by, value: v };
}

export function imageOutputName(inputName: string, ext: string): string {
  const dot = inputName.lastIndexOf(".");
  const stem = dot > 0 ? inputName.slice(0, dot) : inputName;
  return `${stem}.shrinkr${ext}`;
}
