// Messages between the page and the worker.
import type { VerifyResult } from "./verify.ts";

export type ToWorker =
  // Compress `buf`, then decode the result with our own inflate and compare
  // it with `buf` (the check right after compress).
  | { type: "gzip"; id: number; buf: ArrayBuffer }
  // Decode `gz` and compare it with `original`.
  | { type: "verify"; id: number; gz: ArrayBuffer; original: ArrayBuffer };

export type FromWorker =
  | { type: "done"; id: number; buf: ArrayBuffer; crc32: number; ms: number; check: VerifyResult }
  | { type: "verified"; id: number; result: VerifyResult; ms: number }
  | { type: "error"; id: number; message: string };
