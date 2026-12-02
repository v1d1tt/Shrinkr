// Pure formatting helpers for the page. No DOM here, so Vitest tests them.

export function formatBytes(n: number): string {
  return `${n.toLocaleString("en-US")} B`;
}

// Compressed size as a percent of the original. Above 100 means larger.
export function formatRatio(original: number, compressed: number): string {
  if (original === 0) return "n/a";
  return `${((compressed / original) * 100).toFixed(2)} %`;
}

export function formatCrc32(crc: number): string {
  return (crc >>> 0).toString(16).padStart(8, "0");
}

export function formatMs(ms: number): string {
  return ms < 1 ? "under 1 ms" : `${Math.round(ms)} ms`;
}

export function hexBytes(bytes: Uint8Array, count = 16): string[] {
  return Array.from(bytes.subarray(0, count), (b) => b.toString(16).padStart(2, "0"));
}

export interface HeaderFact {
  label: string;
  value: string;
}

// Explain the first bytes of a .gz file (RFC 1952 header + first DEFLATE
// block header), so the page can show what each byte means.
export function describeGzip(bytes: Uint8Array): HeaderFact[] {
  if (bytes.length < 11 || bytes[0] !== 0x1f || bytes[1] !== 0x8b) {
    return [{ label: "Format", value: "not a gzip file" }];
  }
  const method = bytes[2] === 8 ? "08 (DEFLATE)" : `${hex(bytes[2])} (unknown)`;
  const btype = (bytes[10] >> 1) & 0b11;
  const blockKinds = ["stored (no compression)", "fixed Huffman", "dynamic Huffman", "reserved"];
  return [
    { label: "Magic", value: "1f 8b (gzip)" },
    { label: "Method", value: method },
    { label: "First block", value: blockKinds[btype] },
  ];
}

export function outputName(inputName: string, ext = ".gz"): string {
  return `${inputName}${ext}`;
}

function hex(b: number | undefined): string {
  return (b ?? 0).toString(16).padStart(2, "0");
}

export interface Verdict {
  word: string;
  detail: string;
}

// The verdict line for a verify result. `selfCheck` = the check right after
// compress (Shrinkr's own output against the picked file).
export function verdict(r: { match: boolean; error?: string }, selfCheck = false): Verdict {
  if (r.error) return { word: "NO MATCH", detail: `cannot decode: ${r.error}` };
  if (!r.match) return { word: "NO MATCH", detail: "the decoded bytes differ from the original" };
  return { word: "MATCH", detail: selfCheck ? "decoded result equals the original" : "the bytes are identical" };
}
