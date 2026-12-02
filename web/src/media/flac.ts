// WAV -> FLAC with our C++ encoder, and the check with our C++ decoder.
import { sha256Hex } from "../verify.ts";
import { cString, type MediaModule, takeResult, withBytes } from "./wasm.ts";

export interface FlacStats {
  frames: number;
  stereo: { independent: number; leftSide: number; rightSide: number; midSide: number };
  subframes: { constant: number; verbatim: number; fixed: number; lpc: number };
}

export interface FlacOutput {
  blob: Blob;
  bytes: number;
  sampleRate: number;
  channels: number;
  bits: number;
  stats: FlacStats;
}

const PART = 1 << 20;

// Reads the WAV in 1 MB slices, so only one part is in memory at a time.
export async function encodeFlac(mod: MediaModule, file: Blob, onProgress: (done: number) => void, signal?: AbortSignal): Promise<FlacOutput> {
  const head = new Uint8Array(await file.slice(0, PART).arrayBuffer());
  const job = withBytes(mod, head, (p) => mod._sh_flac_create(p, head.length, file.size));
  if (job === 0) throw new Error("Out of memory");
  const parts: Uint8Array[] = [];
  const take = () => {
    const len = mod._sh_flac_out_len(job);
    if (len > 0) {
      const ptr = mod._sh_flac_out_ptr(job);
      parts.push(mod.HEAPU8.slice(ptr, ptr + len));
      mod._sh_flac_out_clear(job);
    }
  };
  try {
    const error = cString(mod, mod._sh_flac_error(job));
    if (error) throw new Error(error);
    const start = mod._sh_flac_data_offset(job);
    const end = start + mod._sh_flac_data_size(job);
    const buf = mod._malloc(PART);
    if (buf === 0) throw new Error("Out of memory");
    try {
      for (let at = start; at < end; at += PART) {
        signal?.throwIfAborted();
        const part = new Uint8Array(await file.slice(at, Math.min(end, at + PART)).arrayBuffer());
        mod.HEAPU8.set(part, buf);
        if (mod._sh_flac_update(job, buf, part.length) !== 0) throw new Error("FLAC encoding failed");
        take();
        onProgress((at + part.length - start) / Math.max(1, end - start));
      }
    } finally {
      mod._free(buf);
    }
    if (mod._sh_flac_finish(job) !== 0) throw new Error("FLAC encoding failed");
    take();
    // The first part starts with a placeholder header; write the final one
    // (sizes, sample count, MD5) over it.
    const header = mod._sh_flac_header(job);
    parts[0].set(mod.HEAPU8.subarray(header, header + 42), 0);
    const s = (i: number) => mod._sh_flac_stat(job, i);
    const blob = new Blob(parts as BlobPart[], { type: "audio/flac" });
    return {
      blob,
      bytes: blob.size,
      sampleRate: mod._sh_flac_rate(job),
      channels: mod._sh_flac_channels(job),
      bits: mod._sh_flac_bits(job),
      stats: {
        frames: s(0),
        stereo: { independent: s(1), leftSide: s(2), rightSide: s(3), midSide: s(4) },
        subframes: { constant: s(5), verbatim: s(6), fixed: s(7), lpc: s(8) },
      },
    };
  } finally {
    mod._sh_flac_destroy(job);
  }
}

export interface FlacCheck {
  match: boolean;
  md5: string; // from STREAMINFO, checked by the decoder
  decodedSha256: string;
  originalSha256: string;
  samples: number;
  error?: string;
}

// Decode the FLAC with our decoder (it checks every CRC and the MD5), then
// compare its samples with the WAV's samples by SHA-256.
export async function checkFlac(mod: MediaModule, flac: Uint8Array, wav: Uint8Array): Promise<FlacCheck> {
  const original = takeResult(mod, withBytes(mod, wav, (p) => mod._sh_wav_samples(p, wav.length))).data;
  const originalSha256 = await sha256Hex(original);
  let decoded: { data: Uint8Array; text: string };
  try {
    decoded = takeResult(mod, withBytes(mod, flac, (p) => mod._sh_flac_decode(p, flac.length, original.length + 1)));
  } catch (e) {
    return { match: false, md5: "", decodedSha256: "", originalSha256, samples: 0, error: e instanceof Error ? e.message : String(e) };
  }
  const info = JSON.parse(decoded.text) as { md5: string; samples: number };
  const decodedSha256 = await sha256Hex(decoded.data);
  return {
    match: decodedSha256 === originalSha256 && decoded.data.length === original.length,
    md5: info.md5,
    decodedSha256,
    originalSha256,
    samples: info.samples,
  };
}
