// Messages between the page and the worker.
export type ToWorker = { type: "gzip"; id: number; buf: ArrayBuffer };

export type FromWorker =
  | { type: "done"; id: number; buf: ArrayBuffer; crc32: number; ms: number }
  | { type: "error"; id: number; message: string };
