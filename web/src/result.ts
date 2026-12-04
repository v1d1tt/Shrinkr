import type { ShrinkrModule } from "./shrinkr-module.ts";
import { readResult } from "./wasm-result.ts";

export type BytesResult = { ok: true; data: Uint8Array } | { ok: false; error: string };

// Copy `input` into wasm memory, call a C function that returns a result
// handle, copy the bytes out and free both.
export function runResult(mod: ShrinkrModule, input: Uint8Array, call: (ptr: number, len: number) => number): BytesResult {
  const inPtr = mod._malloc(Math.max(1, input.length));
  if (inPtr === 0) return { ok: false, error: "out of memory" };
  try {
    mod.HEAPU8.set(input, inPtr);
    const r = readResult(mod, call(inPtr, input.length));
    return r.ok ? { ok: true, data: r.data } : r;
  } finally {
    mod._free(inPtr);
  }
}

// Unwrap a compress result: compressing never fails on valid input, so an
// error here is a real error (for example out of memory).
export function bytesOrThrow(r: BytesResult): Uint8Array {
  if (!r.ok) throw new Error(r.error);
  return r.data;
}
