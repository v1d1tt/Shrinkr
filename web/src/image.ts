// Calls into the image code of the wasm module (wasm/image_bindings.cpp).
// No DOM here, so Vitest runs it in Node against the real module.
import type { ShrinkrModule } from "./shrinkr-module.ts";

// The image functions; they are exported with EMSCRIPTEN_KEEPALIVE.
export interface ImageFns {
  _sh_png_decode(ptr: number, len: number): number;
  _sh_png_optimize(ptr: number, len: number): number;
  _sh_png_encode(ptr: number, len: number, w: number, h: number): number;
  _sh_png_lossy(ptr: number, len: number, w: number, h: number, colors: number, dither: number): number;
  _sh_jpeg(ptr: number, len: number, w: number, h: number, kind: number, value: number): number;
  _sh_png_same(a: number, alen: number, b: number, blen: number): number;
  _sh_quality(a: number, b: number, len: number, w: number, h: number): number;
  _sh_img_ok(r: number): number;
  _sh_img_ptr(r: number): number;
  _sh_img_len(r: number): number;
  _sh_img_error(r: number): number;
  _sh_img_num(r: number, i: number): number;
  _sh_img_free(r: number): void;
}
export type ImageModule = ShrinkrModule & ImageFns;

export type ImgResult = { ok: true; data: Uint8Array; num: number[] } | { ok: false; error: string };

export interface Pixels {
  width: number;
  height: number;
  rgba: Uint8Array; // 8 bits per channel
}

export function isPng(b: Uint8Array): boolean {
  return [0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a].every((v, i) => b[i] === v);
}

export function isJpeg(b: Uint8Array): boolean {
  return b[0] === 0xff && b[1] === 0xd8 && b[2] === 0xff;
}

// Copy each input into wasm memory, call `fn` with the pointers, read the
// result handle (ok flag, bytes, numbers or error text) and free it all.
export function callImg(mod: ImageModule, inputs: Uint8Array[], fn: (ptrs: number[]) => number): ImgResult {
  const ptrs: number[] = [];
  let r = 0;
  try {
    for (const input of inputs) {
      const p = mod._malloc(Math.max(1, input.length));
      if (p === 0) return { ok: false, error: "out of memory" };
      ptrs.push(p);
      mod.HEAPU8.set(input, p);
    }
    r = fn(ptrs);
    if (r === 0) return { ok: false, error: "out of memory" };
    if (mod._sh_img_ok(r) !== 1) return { ok: false, error: cString(mod, mod._sh_img_error(r)) };
    const p = mod._sh_img_ptr(r);
    // slice() copies: wasm memory can move when it grows.
    const data = mod.HEAPU8.slice(p, p + mod._sh_img_len(r));
    const num = Array.from({ length: 8 }, (_, i) => mod._sh_img_num(r, i));
    return { ok: true, data, num };
  } finally {
    if (r !== 0) mod._sh_img_free(r);
    for (const p of ptrs) mod._free(p);
  }
}

function cString(mod: ImageModule, ptr: number): string {
  let end = ptr;
  while (mod.HEAPU8[end] !== 0) end++;
  return new TextDecoder().decode(mod.HEAPU8.subarray(ptr, end));
}

function orThrow(r: ImgResult): { data: Uint8Array; num: number[] } {
  if (!r.ok) throw new Error(r.error);
  return r;
}

export interface PngFacts {
  colorType: number;
  bitDepth: number;
  palette: number;
  strategy: number; // FilterStrategy in png.hpp
  key: boolean; // a tRNS key colour instead of an alpha channel
}

function pngFacts(num: number[]): PngFacts {
  return { colorType: num[0], bitDepth: num[1], palette: num[2], strategy: num[3], key: num[4] === 1 };
}

export function pngDecode(mod: ImageModule, png: Uint8Array): Pixels & { bitDepth: number; colorType: number } {
  const { data, num } = orThrow(callImg(mod, [png], ([p]) => mod._sh_png_decode(p, png.length)));
  return { width: num[0], height: num[1], rgba: data, bitDepth: num[2], colorType: num[3] };
}

export function pngOptimize(mod: ImageModule, png: Uint8Array): { bytes: Uint8Array; png: PngFacts } {
  const { data, num } = orThrow(callImg(mod, [png], ([p]) => mod._sh_png_optimize(p, png.length)));
  return { bytes: data, png: pngFacts(num) };
}

export function pngEncode(mod: ImageModule, px: Pixels): { bytes: Uint8Array; png: PngFacts } {
  const { data, num } = orThrow(
    callImg(mod, [px.rgba], ([p]) => mod._sh_png_encode(p, px.rgba.length, px.width, px.height)),
  );
  return { bytes: data, png: pngFacts(num) };
}

export function pngLossy(
  mod: ImageModule,
  px: Pixels,
  colors: number,
  dither: boolean,
): { bytes: Uint8Array; png: PngFacts; colorsIn: number } {
  const { data, num } = orThrow(
    callImg(mod, [px.rgba], ([p]) => mod._sh_png_lossy(p, px.rgba.length, px.width, px.height, colors, dither ? 1 : 0)),
  );
  return { bytes: data, png: pngFacts(num), colorsIn: num[5] };
}

export type ImageTarget = { by: "quality"; value: number } | { by: "size"; bytes: number } | { by: "ssim"; value: number };

export interface JpegOut {
  bytes: Uint8Array;
  quality: number;
  ssim: number;
  psnr: number;
  reached: boolean;
  encodes: number;
}

export function jpegEncode(mod: ImageModule, px: Pixels, target: ImageTarget): JpegOut {
  const kind = target.by === "quality" ? 0 : target.by === "size" ? 1 : 2;
  const value = target.by === "size" ? target.bytes : target.value;
  const { data, num } = orThrow(
    callImg(mod, [px.rgba], ([p]) => mod._sh_jpeg(p, px.rgba.length, px.width, px.height, kind, value)),
  );
  return { bytes: data, quality: num[0], ssim: num[1], psnr: num[2], reached: num[3] === 1, encodes: num[4] };
}

// 2 = identical pixels, 1 = identical except the hidden colour of fully
// transparent pixels, 0 = different.
export function pngSame(mod: ImageModule, a: Uint8Array, b: Uint8Array): 0 | 1 | 2 {
  const { num } = orThrow(callImg(mod, [a, b], ([pa, pb]) => mod._sh_png_same(pa, a.length, pb, b.length)));
  return num[0] as 0 | 1 | 2;
}

// SSIM and PSNR of two images of the same size (alpha flattened on white).
export function quality(mod: ImageModule, a: Pixels, b: Pixels): { ssim: number; psnr: number } {
  if (a.width !== b.width || a.height !== b.height) throw new Error("the images differ in size");
  const { num } = orThrow(
    callImg(mod, [a.rgba, b.rgba], ([pa, pb]) => mod._sh_quality(pa, pb, a.rgba.length, a.width, a.height)),
  );
  return { ssim: num[0], psnr: num[1] };
}

// Same RGBA, where pixels that are fully transparent in both count as
// equal whatever their colour. 2 / 1 / 0 as pngSame.
export function samePixels(a: Pixels, b: Pixels): 0 | 1 | 2 {
  if (a.width !== b.width || a.height !== b.height || a.rgba.length !== b.rgba.length) return 0;
  let hidden = false;
  for (let i = 0; i < a.rgba.length; i += 4) {
    if (a.rgba[i + 3] !== b.rgba[i + 3]) return 0;
    for (let c = 0; c < 3; c++) {
      if (a.rgba[i + c] !== b.rgba[i + c]) {
        if (a.rgba[i + 3] !== 0) return 0;
        hidden = true;
      }
    }
  }
  return hidden ? 1 : 2;
}
