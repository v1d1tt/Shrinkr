// Messages between the image tab and the image worker.
import type { ImageJob, ImageOutcome } from "./image-job.ts";

export type ToImageWorker = { type: "image"; id: number; buf: ArrayBuffer; job: ImageJob };

export type FromImageWorker =
  | { type: "image-done"; id: number; outcome: ImageOutcome; ms: number }
  | { type: "error"; id: number; message: string };
