// Messages between the page and the worker.
import type { GzMode } from "./jobs.ts";
import type { VerifyResult } from "./verify.ts";

export type ToWorker =
  // Compress `buf` to .gz (in `mode`) and to .shr, then decode both results
  // with our own decoders and compare them with `buf` (the check right
  // after compress).
  | { type: "compress"; id: number; buf: ArrayBuffer; mode: GzMode }
  // Decode `packed` (.gz or .shr) and compare it with `original`.
  | { type: "verify"; id: number; packed: ArrayBuffer; original: ArrayBuffer };

// One compressed result: its bytes, the time to make it, and its check.
export interface Output {
  buf: ArrayBuffer;
  ms: number;
  check: VerifyResult;
}

export type FromWorker =
  | { type: "done"; id: number; gz: Output & { crc32: number }; shr: Output }
  | { type: "verified"; id: number; result: VerifyResult; ms: number }
  | { type: "error"; id: number; message: string };
