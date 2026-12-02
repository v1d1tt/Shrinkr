// MP4 on the page: read a movie from a File in parts, read sample bytes in
// windows, and write fast-start files with our C++ muxer.
import { cString, type MediaModule, takeResult, withBytes, withDoubles } from "./wasm.ts";

export interface TrackInfo {
  index: number;
  id: number;
  handler: string;
  format: string;
  codec: string;
  timescale: number;
  duration: number;
  width: number;
  height: number;
  channels: number;
  sampleRate: number;
  editMediaTime: number;
  samples: number;
  bytes: number;
  config: number[];
  matrix: number[];
}

// Samples as 6 numbers each: offset, size, dts, cts, duration, sync.
export const S = { offset: 0, size: 1, dts: 2, cts: 3, duration: 4, sync: 5, stride: 6 } as const;

export interface Movie {
  handle: number; // C++ Movie; free with closeMovie()
  fileSize: number;
  moovAt: number;
  tracks: TrackInfo[];
  samples(track: number): Float64Array;
}

const MAX_MOOV = 256 << 20;

// Walk the top-level boxes (16 bytes read per box) to find moov, then read
// only moov. A 2 GB file costs a few small reads plus the moov box.
export async function readMovie(mod: MediaModule, file: Blob): Promise<Movie> {
  let at = 0;
  while (at < file.size) {
    const head = new Uint8Array(await file.slice(at, at + 16).arrayBuffer());
    const box = JSON.parse(takeResult(mod, withBytes(mod, head, (p) => mod._sh_mp4_box(p, head.length, at, file.size))).text) as {
      type: string;
      size: number;
    };
    if (box.type === "moov") {
      if (box.size > MAX_MOOV) throw new Error("The moov box is too large.");
      const moov = new Uint8Array(await file.slice(at, at + box.size).arrayBuffer());
      const handle = withBytes(mod, moov, (p) => mod._sh_mp4_parse(p, moov.length, file.size));
      if (handle === 0) throw new Error("Out of memory");
      if (mod._sh_mp4_ok(handle) !== 1) {
        const error = cString(mod, mod._sh_mp4_error(handle));
        mod._sh_mp4_free(handle);
        throw new Error(error);
      }
      const tracks = (JSON.parse(takeResult(mod, mod._sh_mp4_tracks(handle)).text) as Omit<TrackInfo, "index">[]).map((t, index) => ({ ...t, index }));
      const cache = new Map<number, Float64Array>();
      return {
        handle,
        fileSize: file.size,
        moovAt: at,
        tracks,
        samples(track) {
          let s = cache.get(track);
          if (!s) {
            const d = takeResult(mod, mod._sh_mp4_samples(handle, track)).data;
            s = new Float64Array(d.buffer, d.byteOffset, d.byteLength / 8);
            cache.set(track, s);
          }
          return s;
        },
      };
    }
    if (box.size <= 0) break;
    at += box.size;
  }
  throw new Error("No moov box: this is not a complete MP4 file.");
}

export function closeMovie(mod: MediaModule, movie: Movie): void {
  mod._sh_mp4_free(movie.handle);
}

// Reads sample bytes in windows of up to 8 MB of neighbouring samples, so
// there is one File.slice per window, not one per sample.
export class SampleReader {
  private window = new Uint8Array(0);
  private windowAt = 0;
  private readonly file: Blob;

  constructor(file: Blob) {
    this.file = file;
  }

  async read(offset: number, size: number): Promise<Uint8Array> {
    if (offset < this.windowAt || offset + size > this.windowAt + this.window.length) {
      const len = Math.max(size, Math.min(8 << 20, this.file.size - offset));
      this.window = new Uint8Array(await this.file.slice(offset, offset + len).arrayBuffer());
      this.windowAt = offset;
    }
    const from = offset - this.windowAt;
    return this.window.subarray(from, from + size);
  }
}

export interface NewTrack {
  handler: "vide" | "soun";
  timescale: number;
  width?: number;
  height?: number;
  matrix?: number[];
  editMediaTime: number; // -1 = no edit list
  entry: Uint8Array; // a whole sample entry box
  // size, dts, cts, duration, sync per sample
  samples: Float64Array;
}

export type MuxTrack = { copy: number } | NewTrack;

export interface MuxPlan {
  head: Uint8Array;
  order: Uint32Array; // pairs: track, sample
  total: number;
}

// Plan a fast-start file. `copy` tracks come unchanged from `movie`.
export function planMux(mod: MediaModule, tracks: MuxTrack[], audioOnly: boolean, movie?: Movie): MuxPlan {
  const job = mod._sh_mux_create();
  if (job === 0) throw new Error("Out of memory");
  try {
    for (const t of tracks) {
      let index: number;
      if ("copy" in t) {
        if (!movie) throw new Error("copy needs a movie");
        index = mod._sh_mux_copy_track(job, movie.handle, t.copy);
      } else {
        const handler = new TextEncoder().encode(t.handler);
        const matrix = new Int32Array(t.matrix ?? [0x10000, 0, 0, 0, 0x10000, 0, 0, 0, 0x40000000]);
        index = withBytes(mod, handler, (h) =>
          withBytes(mod, t.entry, (e) =>
            withBytes(mod, new Uint8Array(matrix.buffer), (m) =>
              mod._sh_mux_add_track(job, h, t.timescale, t.width ?? 0, t.height ?? 0, t.editMediaTime, e, t.entry.length, m),
            ),
          ),
        );
        if (index >= 0 && withDoubles(mod, t.samples, (p) => mod._sh_mux_add_samples(job, index, p, t.samples.length / 5)) !== 0) index = -1;
      }
      if (index < 0) throw new Error("Could not add a track to the MP4");
    }
    if (mod._sh_mux_run(job, audioOnly ? 1 : 0) !== 0) throw new Error(cString(mod, mod._sh_mux_error(job)));
    const headPtr = mod._sh_mux_head_ptr(job);
    const head = mod.HEAPU8.slice(headPtr, headPtr + mod._sh_mux_head_len(job));
    const orderPtr = mod._sh_mux_order_ptr(job);
    const order = new Uint32Array(mod.HEAPU8.slice(orderPtr, orderPtr + mod._sh_mux_order_len(job) * 8).buffer);
    return { head, order, total: mod._sh_mux_total(job) };
  } finally {
    mod._sh_mux_destroy(job);
  }
}

// Lossless: copy every audio and video track into a fast-start file. The
// output Blob is made of file.slice() parts, which are references, so no
// sample bytes are read or copied here; neighbouring ranges are merged.
export function remuxFastStart(mod: MediaModule, file: Blob, movie: Movie): Blob {
  const keep = movie.tracks.filter((t) => t.handler === "vide" || t.handler === "soun");
  if (keep.length === 0) throw new Error("The file has no audio or video track.");
  const plan = planMux(mod, keep.map((t) => ({ copy: t.index })), keep.every((t) => t.handler === "soun"), movie);
  const parts: BlobPart[] = [plan.head as BlobPart];
  let from = -1;
  let to = -1;
  for (let i = 0; i < plan.order.length; i += 2) {
    const s = movie.samples(keep[plan.order[i]].index);
    const k = plan.order[i + 1] * S.stride;
    const offset = s[k + S.offset];
    const end = offset + s[k + S.size];
    if (offset === to) {
      to = end;
    } else {
      if (from >= 0) parts.push(file.slice(from, to));
      from = offset;
      to = end;
    }
  }
  if (from >= 0) parts.push(file.slice(from, to));
  return new Blob(parts, { type: keep.some((t) => t.handler === "vide") ? "video/mp4" : "audio/mp4" });
}

// Join the mux head and the sample bytes in plan order.
export function assemble(plan: MuxPlan, sampleData: Uint8Array[][], type: string): Blob {
  const parts: BlobPart[] = [plan.head as BlobPart];
  for (let i = 0; i < plan.order.length; i += 2) parts.push(sampleData[plan.order[i]][plan.order[i + 1]] as BlobPart);
  return new Blob(parts, { type });
}

export function avc1Entry(mod: MediaModule, width: number, height: number, avcc: Uint8Array): Uint8Array {
  return takeResult(mod, withBytes(mod, avcc, (p) => mod._sh_mp4_avc1_entry(width, height, p, avcc.length))).data;
}

export function mp4aEntry(mod: MediaModule, channels: number, rate: number, asc: Uint8Array | undefined, bitrate: number): Uint8Array {
  const c = asc ?? new Uint8Array();
  return takeResult(mod, withBytes(mod, c, (p) => mod._sh_mp4_mp4a_entry(channels, rate, p, c.length, bitrate))).data;
}

export function opusEntry(mod: MediaModule, channels: number, opusHead: Uint8Array | undefined): Uint8Array {
  const h = opusHead ?? new Uint8Array();
  return takeResult(mod, withBytes(mod, h, (p) => mod._sh_mp4_opus_entry(channels, p, h.length))).data;
}
