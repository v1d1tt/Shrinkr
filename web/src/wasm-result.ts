// Reads the one result handle that every wasm function returns
// (wasm/result.hpp): ok flag, bytes, error text, text and 8 numbers.
import type { ShrinkrModule } from "./shrinkr-module.ts";

export type WasmRead =
  | { ok: true; data: Uint8Array; text: string; num: number[] }
  | { ok: false; error: string };

// A NUL-terminated UTF-8 string in wasm memory.
export function cString(mod: ShrinkrModule, ptr: number): string {
  let end = ptr;
  while (mod.HEAPU8[end] !== 0) end++;
  return new TextDecoder().decode(mod.HEAPU8.subarray(ptr, end));
}

// Copy everything out of result handle `r` and free it. A 0 handle means
// the result itself could not be allocated.
export function readResult(mod: ShrinkrModule, r: number): WasmRead {
  if (r === 0) return { ok: false, error: "out of memory" };
  try {
    if (mod._sh_res_ok(r) !== 1) return { ok: false, error: cString(mod, mod._sh_res_error(r)) };
    const ptr = mod._sh_res_ptr(r);
    return {
      ok: true,
      // slice() copies: wasm memory can move when it grows.
      data: mod.HEAPU8.slice(ptr, ptr + mod._sh_res_len(r)),
      text: cString(mod, mod._sh_res_text(r)),
      num: Array.from({ length: 8 }, (_, i) => mod._sh_res_num(r, i)),
    };
  } finally {
    mod._sh_res_free(r);
  }
}
