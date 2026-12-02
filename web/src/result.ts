import type { ShrinkrModule } from "./shrinkr-module.ts";

export type BytesResult = { ok: true; data: Uint8Array } | { ok: false; error: string };

// Copy `input` into wasm memory, call a C function that returns a result
// handle (ok flag, bytes or error text), copy the bytes out and free both.
export function runResult(mod: ShrinkrModule, input: Uint8Array, call: (ptr: number, len: number) => number): BytesResult {
  const inPtr = mod._malloc(Math.max(1, input.length));
  if (inPtr === 0) return { ok: false, error: "out of memory" };
  let result = 0;
  try {
    mod.HEAPU8.set(input, inPtr);
    result = call(inPtr, input.length);
    if (result === 0) return { ok: false, error: "out of memory" };
    if (mod._sh_result_ok(result) !== 1) return { ok: false, error: readCString(mod, mod._sh_result_error(result)) };
    const ptr = mod._sh_result_ptr(result);
    // slice() copies: wasm memory can move when it grows.
    return { ok: true, data: mod.HEAPU8.slice(ptr, ptr + mod._sh_result_len(result)) };
  } finally {
    if (result !== 0) mod._sh_result_free(result);
    mod._free(inPtr);
  }
}

function readCString(mod: ShrinkrModule, ptr: number): string {
  let end = ptr;
  while (mod.HEAPU8[end] !== 0) end++;
  return new TextDecoder().decode(mod.HEAPU8.subarray(ptr, end));
}

// Unwrap a compress result: compressing never fails on valid input, so an
// error here is a real error (for example out of memory).
export function bytesOrThrow(r: BytesResult): Uint8Array {
  if (!r.ok) throw new Error(r.error);
  return r.data;
}
