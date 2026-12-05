// ZIP: one or more files in one archive, written and read by our own C++
// (core/src/zip.cpp). Each file is DEFLATE in the chosen mode, or stored
// when DEFLATE would make it larger.
import type { GzMode } from "./jobs.ts";
import type { ShrinkrModule } from "./shrinkr-module.ts";
import { runResult } from "./result.ts";
import { readResult } from "./wasm-result.ts";
import { sha256Hex, type VerifyResult } from "./verify.ts";

export interface ZipInput {
  name: string;
  data: Uint8Array;
  lastModified: number; // ms since 1970, as File.lastModified
}

export interface ZipEntry {
  name: string;
  data: Uint8Array;
}

// Names as they go into the archive: no folder separators, never empty,
// and a repeated name gets " (2)", " (3)", ... before its extension.
export function zipNames(names: string[]): string[] {
  const used = new Set<string>();
  return names.map((raw) => {
    const name = raw.replace(/[/\\]/g, "_") || "file";
    const dot = name.lastIndexOf(".");
    const [stem, ext] = dot > 0 ? [name.slice(0, dot), name.slice(dot)] : [name, ""];
    let candidate = name;
    for (let n = 2; used.has(candidate); n++) candidate = `${stem} (${n})${ext}`;
    used.add(candidate);
    return candidate;
  });
}

// File time (local) as MS-DOS date (high 16 bits) and time (low 16 bits),
// two-second steps. ZIP cannot hold dates before 1980 or after 2107.
export function dosTime(ms: number): number {
  const d = new Date(ms);
  const year = d.getFullYear();
  if (year < 1980) return 0x00210000; // 1980-01-01 00:00
  if (year > 2107) return 0xff9fbf7d; // 2107-12-31 23:59:58
  const date = ((year - 1980) << 9) | ((d.getMonth() + 1) << 5) | d.getDate();
  const time = (d.getHours() << 11) | (d.getMinutes() << 5) | (d.getSeconds() >> 1);
  return ((date << 16) | time) >>> 0;
}

// Compress every file into one ZIP. Each file is copied into wasm memory
// whole, one at a time.
export function zipWithModule(mod: ShrinkrModule, files: ZipInput[], mode: GzMode): Uint8Array {
  const handle = mod._sh_zip_create(mode === "max" ? 1 : 0);
  if (handle === 0) throw new Error("out of memory");
  try {
    const names = zipNames(files.map((f) => f.name));
    files.forEach((f, i) => {
      const name = new TextEncoder().encode(names[i]);
      const namePtr = mod._malloc(Math.max(1, name.length));
      const dataPtr = mod._malloc(Math.max(1, f.data.length));
      try {
        if (namePtr === 0 || dataPtr === 0) throw new Error("out of memory");
        mod.HEAPU8.set(name, namePtr);
        mod.HEAPU8.set(f.data, dataPtr);
        const r = readResult(mod, mod._sh_zip_add(handle, namePtr, name.length, dataPtr, f.data.length, dosTime(f.lastModified)));
        if (!r.ok) throw new Error(r.error);
      } finally {
        if (namePtr !== 0) mod._free(namePtr);
        if (dataPtr !== 0) mod._free(dataPtr);
      }
    });
    const r = readResult(mod, mod._sh_zip_finish(handle));
    if (!r.ok) throw new Error(r.error);
    return r.data;
  } finally {
    mod._sh_zip_destroy(handle);
  }
}

// Read every entry with our own reader (checks each CRC-32). Decoded files
// together larger than `maxOutput` bytes are an error.
export function unzipWithModule(
  mod: ShrinkrModule,
  zip: Uint8Array,
  maxOutput: number,
): { ok: true; entries: ZipEntry[] } | { ok: false; error: string } {
  const r = runResult(mod, zip, (p, n) => mod._sh_unzip(p, n, maxOutput));
  if (!r.ok) return r;
  // Each entry: name length (u32), name, data length (u32), data.
  const view = new DataView(r.data.buffer, r.data.byteOffset, r.data.byteLength);
  const entries: ZipEntry[] = [];
  for (let at = 0; at < r.data.length; ) {
    const nameLen = view.getUint32(at, true);
    const name = new TextDecoder().decode(r.data.subarray(at + 4, at + 4 + nameLen));
    at += 4 + nameLen;
    const len = view.getUint32(at, true);
    entries.push({ name, data: r.data.subarray(at + 4, at + 4 + len) });
    at += 4 + len;
  }
  return { ok: true, entries };
}

function concat(parts: Uint8Array[]): Uint8Array {
  const out = new Uint8Array(parts.reduce((n, p) => n + p.length, 0));
  let at = 0;
  for (const p of parts) {
    out.set(p, at);
    at += p.length;
  }
  return out;
}

// The check after compress for a ZIP: decode it with our reader, then the
// names, the sizes and the SHA-256 of all files together must match.
export async function verifyZipWithModule(mod: ShrinkrModule, zip: Uint8Array, files: ZipInput[]): Promise<VerifyResult> {
  const original = concat(files.map((f) => f.data));
  const originalSha256 = await sha256Hex(original);
  const failed = (error: string): VerifyResult => ({
    match: false,
    error,
    decodedSize: 0,
    originalSize: original.length,
    originalSha256,
  });
  const back = unzipWithModule(mod, zip, original.length + 1);
  if (!back.ok) return failed(back.error === "ZIP contents larger than the limit" ? "decodes to more bytes than the originals" : back.error);
  const names = zipNames(files.map((f) => f.name));
  if (back.entries.length !== files.length) return failed(`${back.entries.length} files, expected ${files.length}`);
  const sameShape = back.entries.every((e, i) => e.name === names[i] && e.data.length === files[i].data.length);
  const decoded = concat(back.entries.map((e) => e.data));
  const decodedSha256 = await sha256Hex(decoded);
  return {
    match: sameShape && decodedSha256 === originalSha256,
    ...(sameShape ? {} : { error: "names or sizes differ" }),
    decodedSize: decoded.length,
    originalSize: original.length,
    decodedSha256,
    originalSha256,
  };
}
