// Messages between the page and the media worker. Files and results cross
// as Blobs: structured clone passes a Blob by reference, with no copy.
import type { MediaKind } from "./sniff.ts";

export type MediaJob =
  | { type: "inspect"; file: File }
  | { type: "flac"; file: File }
  | { type: "flac-check"; flac: File; wav: File }
  | { type: "remux"; file: File }
  | { type: "video"; file: File; targetBytes: number }
  | { type: "m4a"; file: File; bitrate: number };

export type ToMedia = (MediaJob & { id: number }) | { type: "cancel"; id: number };

export interface Fact {
  label: string;
  value: string;
}

export interface Check {
  ok: boolean;
  word: string; // MATCH, NO MATCH, READS BACK, ...
  detail: string;
  hashes?: Fact[];
}

export type FromMedia =
  | { type: "inspected"; id: number; kind: MediaKind; facts: Fact[]; hasVideo: boolean; hasAudio: boolean }
  | { type: "progress"; id: number; label: string; done: number }
  | { type: "done"; id: number; blob?: Blob; name?: string; facts: Fact[]; check?: Check; ms: number }
  | { type: "error"; id: number; message: string };
