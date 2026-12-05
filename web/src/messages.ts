// Messages between the page and the worker.
import type { GzMode } from "./jobs.ts";
import type { VerifyResult } from "./verify.ts";

export type ToWorker =
  // One file: compress it to .gz (in `mode`), .shr and .zip. Several files:
  // compress them into one .zip. Then decode every result with our own
  // decoders and compare it with the input (the check right after compress).
  | { type: "compress"; id: number; files: InputFile[]; mode: GzMode }
  // Decode `packed` (.gz or .shr) and compare it with `original`.
  | { type: "verify"; id: number; packed: ArrayBuffer; original: ArrayBuffer };

export interface InputFile {
  name: string;
  buf: ArrayBuffer;
  lastModified: number;
}

// One compressed result: its bytes, the time to make it, and its check.
export interface Output {
  buf: ArrayBuffer;
  ms: number;
  check: VerifyResult;
}

export type FromWorker =
  // gz and shr only for one file; a .zip always.
  | { type: "done"; id: number; gz?: Output & { crc32: number }; shr?: Output; zip: Output }
  | { type: "verified"; id: number; result: VerifyResult; ms: number }
  | { type: "error"; id: number; message: string };
