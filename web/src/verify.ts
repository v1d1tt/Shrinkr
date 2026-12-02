import type { ShrinkrModule } from "./shrinkr-module.ts";

export type GunzipResult = { ok: true; data: Uint8Array } | { ok: false; error: string };

// Decode a .gz with our own inflate (C++ in wasm). `maxOutput` stops a
// decompression bomb: decoding fails once the output passes it.
export function gunzipWithModule(mod: ShrinkrModule, gz: Uint8Array, maxOutput: number): GunzipResult {
  const inPtr = mod._malloc(Math.max(1, gz.length));
  if (inPtr === 0) return { ok: false, error: "out of memory" };
  let result = 0;
  try {
    mod.HEAPU8.set(gz, inPtr);
    result = mod._sh_gunzip(inPtr, gz.length, maxOutput);
    if (result === 0) return { ok: false, error: "out of memory" };
    if (mod._sh_result_ok(result) !== 1) return { ok: false, error: readCString(mod, mod._sh_result_error(result)) };
    const ptr = mod._sh_result_ptr(result);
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

export async function sha256Hex(data: Uint8Array): Promise<string> {
  const digest = await crypto.subtle.digest("SHA-256", data as Uint8Array<ArrayBuffer>);
  return Array.from(new Uint8Array(digest), (b) => b.toString(16).padStart(2, "0")).join("");
}

export interface VerifyResult {
  match: boolean;
  // Why there is no match: the .gz did not decode, or decoded to other bytes.
  error?: string;
  decodedSize: number;
  originalSize: number;
  decodedSha256?: string;
  originalSha256: string;
}

// Decode `gz` and compare the result with `original` by SHA-256. The output
// limit is the original's size + 1: a longer output cannot match, so the
// decoder stops early instead of filling memory.
export async function verifyWithModule(mod: ShrinkrModule, gz: Uint8Array, original: Uint8Array): Promise<VerifyResult> {
  const originalSha256 = await sha256Hex(original);
  const decoded = gunzipWithModule(mod, gz, original.length + 1);
  if (!decoded.ok) {
    const error = decoded.error === "output is larger than the limit" ? "decodes to more bytes than the original" : decoded.error;
    return { match: false, error, decodedSize: 0, originalSize: original.length, originalSha256 };
  }
  const decodedSha256 = await sha256Hex(decoded.data);
  return {
    match: decodedSha256 === originalSha256 && decoded.data.length === original.length,
    decodedSize: decoded.data.length,
    originalSize: original.length,
    decodedSha256,
    originalSha256,
  };
}
