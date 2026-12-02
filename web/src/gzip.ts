import type { ShrinkrModule } from "./shrinkr-module.ts";
import { bytesOrThrow, runResult } from "./result.ts";

export interface GzipResult {
  bytes: Uint8Array;
  crc32: number;
}

// Feed `input` to the C++ GzipWriter in parts of `partSize` bytes. Only one
// part lives in wasm memory at a time; output is copied out after each part.
export function gzipWithModule(mod: ShrinkrModule, input: Uint8Array, partSize = 1 << 20): GzipResult {
  const handle = mod._sh_gzip_create();
  if (handle === 0) throw new Error("Out of memory");
  const inPtr = mod._malloc(Math.max(1, Math.min(partSize, input.length)));
  const parts: Uint8Array[] = [];
  const takeOutput = () => {
    const len = mod._sh_gzip_out_len(handle);
    if (len > 0) {
      const ptr = mod._sh_gzip_out_ptr(handle);
      // slice() copies: wasm memory can move when it grows.
      parts.push(mod.HEAPU8.slice(ptr, ptr + len));
      mod._sh_gzip_out_clear(handle);
    }
  };
  try {
    if (inPtr === 0) throw new Error("Out of memory");
    for (let at = 0; at < input.length; at += partSize) {
      const part = input.subarray(at, at + partSize);
      mod.HEAPU8.set(part, inPtr);
      if (mod._sh_gzip_update(handle, inPtr, part.length) !== 0) throw new Error("Compression failed");
      takeOutput();
    }
    if (mod._sh_gzip_finish(handle) !== 0) throw new Error("Compression failed");
    takeOutput();
    const crc32 = mod._sh_gzip_crc(handle) >>> 0;
    return { bytes: concat(parts), crc32 };
  } finally {
    if (inPtr !== 0) mod._free(inPtr);
    mod._sh_gzip_destroy(handle);
  }
}

function concat(parts: Uint8Array[]): Uint8Array {
  const total = parts.reduce((n, p) => n + p.length, 0);
  const out = new Uint8Array(total);
  let at = 0;
  for (const p of parts) {
    out.set(p, at);
    at += p.length;
  }
  return out;
}

// Max mode: binary-tree match finder, optimal parsing, block splitting. It
// works on the whole file at once. The output is a standard .gz.
export function gzipMaxWithModule(mod: ShrinkrModule, input: Uint8Array): GzipResult {
  const bytes = bytesOrThrow(runResult(mod, input, (p, n) => mod._sh_gzip_max(p, n)));
  return { bytes, crc32: gzipTrailerCrc(bytes) };
}

// The CRC-32 in a gzip trailer (the 8 last bytes: CRC-32, then size).
export function gzipTrailerCrc(gz: Uint8Array): number {
  const n = gz.length;
  return (gz[n - 8] | (gz[n - 7] << 8) | (gz[n - 6] << 16) | (gz[n - 5] << 24)) >>> 0;
}
