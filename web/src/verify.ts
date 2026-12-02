import type { ShrinkrModule } from "./shrinkr-module.ts";
import { type BytesResult, runResult } from "./result.ts";
import { isShr, unshrWithModule } from "./shr.ts";

export type GunzipResult = BytesResult;

// Decode a .gz with our own inflate (C++ in wasm). `maxOutput` stops a
// decompression bomb: decoding fails once the output passes it.
export function gunzipWithModule(mod: ShrinkrModule, gz: Uint8Array, maxOutput: number): GunzipResult {
  return runResult(mod, gz, (p, n) => mod._sh_gunzip(p, n, maxOutput));
}

// Decode a .gz or a .shr file; the format comes from the first bytes, not
// from the file name.
export function decodeWithModule(mod: ShrinkrModule, file: Uint8Array, maxOutput: number): BytesResult {
  return isShr(file) ? unshrWithModule(mod, file, maxOutput) : gunzipWithModule(mod, file, maxOutput);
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

// Decode `gz` (a .gz or a .shr file) and compare the result with
// `original` by SHA-256. The output
// limit is the original's size + 1: a longer output cannot match, so the
// decoder stops early instead of filling memory.
export async function verifyWithModule(mod: ShrinkrModule, gz: Uint8Array, original: Uint8Array): Promise<VerifyResult> {
  const originalSha256 = await sha256Hex(original);
  const decoded = decodeWithModule(mod, gz, original.length + 1);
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
