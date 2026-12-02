// Typed access to the audio and video functions of the wasm module
// (wasm/media_bindings.cpp), and the helpers that move bytes in and out.
import type { ShrinkrModule } from "../shrinkr-module.ts";

type Ptr = number;
export interface MediaModule extends ShrinkrModule {
  _sh_mres_ok(r: Ptr): number;
  _sh_mres_ptr(r: Ptr): Ptr;
  _sh_mres_len(r: Ptr): number;
  _sh_mres_error(r: Ptr): Ptr;
  _sh_mres_text(r: Ptr): Ptr;
  _sh_mres_free(r: Ptr): void;

  _sh_flac_create(head: Ptr, len: number, fileSize: number): Ptr;
  _sh_flac_error(j: Ptr): Ptr;
  _sh_flac_data_offset(j: Ptr): number;
  _sh_flac_data_size(j: Ptr): number;
  _sh_flac_rate(j: Ptr): number;
  _sh_flac_channels(j: Ptr): number;
  _sh_flac_bits(j: Ptr): number;
  _sh_flac_update(j: Ptr, pcm: Ptr, len: number): number;
  _sh_flac_finish(j: Ptr): number;
  _sh_flac_out_ptr(j: Ptr): Ptr;
  _sh_flac_out_len(j: Ptr): number;
  _sh_flac_out_clear(j: Ptr): void;
  _sh_flac_header(j: Ptr): Ptr;
  _sh_flac_stat(j: Ptr, i: number): number;
  _sh_flac_destroy(j: Ptr): void;
  _sh_flac_decode(file: Ptr, len: number, maxPcm: number): Ptr;
  _sh_wav_samples(file: Ptr, len: number): Ptr;

  _sh_mp4_box(head: Ptr, len: number, offset: number, fileSize: number): Ptr;
  _sh_mp4_parse(moov: Ptr, len: number, fileSize: number): Ptr;
  _sh_mp4_ok(m: Ptr): number;
  _sh_mp4_error(m: Ptr): Ptr;
  _sh_mp4_tracks(m: Ptr): Ptr;
  _sh_mp4_samples(m: Ptr, track: number): Ptr;
  _sh_mp4_free(m: Ptr): void;

  _sh_mux_create(): Ptr;
  _sh_mux_copy_track(j: Ptr, movie: Ptr, track: number): number;
  _sh_mux_add_track(j: Ptr, handler: Ptr, timescale: number, w: number, h: number, edit: number, entry: Ptr, len: number, matrix: Ptr): number;
  _sh_mux_add_samples(j: Ptr, track: number, samples: Ptr, count: number): number;
  _sh_mux_run(j: Ptr, audioOnly: number): number;
  _sh_mux_error(j: Ptr): Ptr;
  _sh_mux_head_ptr(j: Ptr): Ptr;
  _sh_mux_head_len(j: Ptr): number;
  _sh_mux_order_ptr(j: Ptr): Ptr;
  _sh_mux_order_len(j: Ptr): number;
  _sh_mux_total(j: Ptr): number;
  _sh_mux_destroy(j: Ptr): void;
  _sh_mp4_avc1_entry(w: number, h: number, avcc: Ptr, len: number): Ptr;
  _sh_mp4_mp4a_entry(channels: number, rate: number, asc: Ptr, len: number, bitrate: number): Ptr;
  _sh_mp4_opus_entry(channels: number, head: Ptr, len: number): Ptr;
}

export function cString(mod: ShrinkrModule, ptr: Ptr): string {
  let end = ptr;
  while (mod.HEAPU8[end] !== 0) end++;
  return new TextDecoder().decode(mod.HEAPU8.subarray(ptr, end));
}

// Copy `bytes` into wasm memory for the length of `fn`.
export function withBytes<T>(mod: ShrinkrModule, bytes: Uint8Array, fn: (ptr: Ptr) => T): T {
  const ptr = mod._malloc(Math.max(1, bytes.length));
  if (ptr === 0) throw new Error("Out of memory");
  try {
    mod.HEAPU8.set(bytes, ptr);
    return fn(ptr);
  } finally {
    mod._free(ptr);
  }
}

export interface Taken {
  data: Uint8Array;
  text: string;
}

// Read a Result handle (bytes and text are copied out), free it, and throw
// its error if it failed.
export function takeResult(mod: MediaModule, r: Ptr): Taken {
  if (r === 0) throw new Error("Out of memory");
  try {
    if (mod._sh_mres_ok(r) !== 1) throw new Error(cString(mod, mod._sh_mres_error(r)));
    const ptr = mod._sh_mres_ptr(r);
    // slice() copies: wasm memory can move when it grows.
    return { data: mod.HEAPU8.slice(ptr, ptr + mod._sh_mres_len(r)), text: cString(mod, mod._sh_mres_text(r)) };
  } finally {
    mod._sh_mres_free(r);
  }
}

// A Float64Array view must start at a multiple of 8 in wasm memory.
export function withDoubles<T>(mod: ShrinkrModule, values: Float64Array, fn: (ptr: Ptr) => T): T {
  const ptr = mod._malloc(Math.max(8, values.byteLength));
  if (ptr === 0) throw new Error("Out of memory");
  try {
    new Float64Array(mod.HEAPU8.buffer, ptr, values.length).set(values);
    return fn(ptr);
  } finally {
    mod._free(ptr);
  }
}
