// Video re-encode: our MP4 reader -> the browser's H.264 decoder and encoder
// (WebCodecs) -> our fast-start muxer. Audio is copied as it is.
import { containerOverhead, searchBitrate } from "./target.ts";
import { type MediaModule } from "./wasm.ts";
import { avc1Entry, type Movie, planMux, S, SampleReader, type TrackInfo } from "./mp4.ts";

export interface VideoProgress {
  phase: "measure" | "encode";
  done: number; // 0..1
  step?: number;
}

interface Encoded {
  data: Uint8Array;
  pts: number; // in the source track's timescale
  duration: number; // microseconds
  key: boolean;
}

interface RunResult {
  chunks: Encoded[];
  avcc?: Uint8Array;
  codec: string;
  bytes: number;
  seconds: number;
}

// H.264 levels by macroblocks per frame and per second (ITU-T H.264 table A-1).
const LEVELS: [number, number, number][] = [
  [0x1f, 3600, 108_000], // 3.1: 720p30
  [0x20, 5120, 216_000], // 3.2
  [0x28, 8192, 245_760], // 4.0: 1080p30
  [0x2a, 8704, 522_240], // 4.2: 1080p60
  [0x32, 22_080, 589_824], // 5.0
  [0x33, 36_864, 983_040], // 5.1: 2160p30
  [0x34, 36_864, 2_073_600], // 5.2: 2160p60
];

function codecCandidates(width: number, height: number, fps: number): string[] {
  const mbs = Math.ceil(width / 16) * Math.ceil(height / 16);
  const level = LEVELS.find(([, perFrame, perSecond]) => mbs <= perFrame && mbs * fps <= perSecond)?.[0] ?? 0x34;
  const l = level.toString(16).padStart(2, "0");
  // High, Main, Constrained Baseline: the first one the browser can encode wins.
  return [`avc1.6400${l}`, `avc1.4d00${l}`, `avc1.42e0${l}`];
}

export function videoTrack(movie: Movie): TrackInfo {
  const v = movie.tracks.find((t) => t.handler === "vide");
  if (!v) throw new Error("The file has no video track.");
  if (!v.codec.startsWith("avc1") && !v.codec.startsWith("avc3")) {
    throw new Error(`The video is ${v.format}; Shrinkr re-encodes H.264 video only.`);
  }
  return v;
}

const us = (t: number, timescale: number) => Math.round((t * 1e6) / timescale);

// A short real encode with a time limit. isConfigSupported() is not enough:
// Safari 27 says yes to H.264 Main and High, but then its flush() never
// returns (tested 2026-12-02). Baseline works there.
async function selfTest(config: VideoEncoderConfig, ms = 3000): Promise<boolean> {
  let chunks = 0;
  let description = false;
  let failed = false;
  const encoder = new VideoEncoder({
    output: (c, meta) => {
      chunks++;
      description ||= !!meta?.decoderConfig?.description;
    },
    error: () => (failed = true),
  });
  try {
    encoder.configure(config);
    const canvas = new OffscreenCanvas(config.width, config.height);
    const ctx = canvas.getContext("2d")!;
    for (let i = 0; i < 8; i++) {
      ctx.fillStyle = `rgb(${i * 30}, 90, 160)`;
      ctx.fillRect(0, 0, config.width, config.height);
      const frame = new VideoFrame(canvas, { timestamp: i * 33_333 });
      encoder.encode(frame, { keyFrame: i === 0 });
      frame.close();
    }
    let timer: ReturnType<typeof setTimeout> | undefined;
    const done = await Promise.race([
      encoder.flush().then(() => true, () => false),
      new Promise<boolean>((resolve) => (timer = setTimeout(() => resolve(false), ms))),
    ]);
    clearTimeout(timer);
    return done && !failed && chunks > 0 && description;
  } catch {
    return false;
  } finally {
    if (encoder.state !== "closed") encoder.close();
  }
}

// The first H.264 setting that really encodes here, best first: High, then
// Main, each with frame reordering ("quality") and without ("realtime"),
// then Baseline. Found once per size and frame rate, then reused.
const working = new Map<string, Omit<VideoEncoderConfig, "bitrate">>();

async function encoderConfig(track: TrackInfo, fps: number, bitrate: number): Promise<VideoEncoderConfig> {
  const key = `${track.width}x${track.height}@${fps.toFixed(2)}`;
  const known = working.get(key);
  if (known) return { ...known, bitrate };
  const [high, main, baseline] = codecCandidates(track.width, track.height, fps);
  const tries: [string, LatencyMode][] = [
    [high, "quality"],
    [high, "realtime"],
    [main, "quality"],
    [main, "realtime"],
    [baseline, "quality"],
  ];
  for (const [codec, latencyMode] of tries) {
    const config: VideoEncoderConfig = {
      codec,
      width: track.width,
      height: track.height,
      bitrate,
      framerate: fps,
      bitrateMode: "variable",
      latencyMode,
      avc: { format: "avc" },
    };
    if (!(await VideoEncoder.isConfigSupported(config)).supported) continue;
    if (!(await selfTest(config))) continue;
    working.set(key, config);
    return config;
  }
  throw new Error(`This browser cannot encode H.264 at ${track.width}x${track.height}.`);
}

// Decode samples [from, to) (from = a key frame) and encode them again.
async function run(
  track: TrackInfo,
  samples: Float64Array,
  reader: SampleReader,
  from: number,
  to: number,
  bitrate: number,
  fps: number,
  keep: boolean,
  onProgress: (done: number) => void,
  signal?: AbortSignal,
): Promise<RunResult> {
  const config = await encoderConfig(track, fps, bitrate);
  const result: RunResult = { chunks: [], codec: config.codec, bytes: 0, seconds: 0 };
  const ptsOf = new Map<number, number>(); // microseconds -> source cts
  let failure: Error | undefined;
  let frames = 0;
  const gop = Math.max(1, Math.round(fps * 2)); // a key frame every 2 seconds

  const encoder = new VideoEncoder({
    output: (chunk, meta) => {
      result.bytes += chunk.byteLength;
      result.seconds += (chunk.duration ?? 1e6 / fps) / 1e6;
      if (meta?.decoderConfig?.description && !result.avcc) {
        const d = meta.decoderConfig.description;
        result.avcc = ArrayBuffer.isView(d) ? new Uint8Array(d.buffer, d.byteOffset, d.byteLength).slice() : new Uint8Array(d as ArrayBuffer).slice();
      }
      if (keep) {
        const data = new Uint8Array(chunk.byteLength);
        chunk.copyTo(data);
        const pts = ptsOf.get(chunk.timestamp) ?? Math.round((chunk.timestamp * track.timescale) / 1e6);
        result.chunks.push({ data, pts, duration: chunk.duration ?? 1e6 / fps, key: chunk.type === "key" });
      }
    },
    error: (e) => (failure = e instanceof Error ? e : new Error(String(e))),
  });
  encoder.configure(config);

  const decoder = new VideoDecoder({
    output: (frame) => {
      encoder.encode(frame, { keyFrame: frames % gop === 0 });
      frames++;
      frame.close();
    },
    error: (e) => (failure = e instanceof Error ? e : new Error(String(e))),
  });
  const decoderConfig: VideoDecoderConfig = {
    codec: track.codec,
    description: new Uint8Array(track.config),
    codedWidth: track.width,
    codedHeight: track.height,
  };
  if (!(await VideoDecoder.isConfigSupported(decoderConfig)).supported) {
    throw new Error(`This browser cannot decode ${track.codec}.`);
  }
  decoder.configure(decoderConfig);

  // Keep a few frames in flight: enough to keep both codecs busy, few
  // enough that decoded frames (several MB each) do not pile up.
  const busy = () => decoder.decodeQueueSize > 8 || encoder.encodeQueueSize > 8;
  const settle = () => new Promise<void>((resolve) => setTimeout(resolve, 0));
  try {
    for (let i = from; i < to; i++) {
      signal?.throwIfAborted();
      if (failure) throw failure;
      const k = i * S.stride;
      const data = await reader.read(samples[k + S.offset], samples[k + S.size]);
      const timestamp = us(samples[k + S.cts], track.timescale);
      ptsOf.set(timestamp, samples[k + S.cts]);
      decoder.decode(
        new EncodedVideoChunk({
          type: samples[k + S.sync] ? "key" : "delta",
          timestamp,
          duration: us(samples[k + S.duration], track.timescale),
          data,
        }),
      );
      while (busy()) await settle();
      if ((i - from) % 30 === 0) onProgress((i - from) / (to - from));
    }
    await decoder.flush();
    await encoder.flush();
    if (failure) throw failure;
  } finally {
    if (decoder.state !== "closed") decoder.close();
    if (encoder.state !== "closed") encoder.close();
  }
  onProgress(1);
  return result;
}

function keyFrames(samples: Float64Array): number[] {
  const keys: number[] = [];
  for (let i = 0; i < samples.length / S.stride; i++) if (samples[i * S.stride + S.sync]) keys.push(i);
  return keys;
}

// Up to three clips of about 1.5 s, each from a key frame, spread over the
// video. A short video is one clip.
function sampleClips(samples: Float64Array, fps: number): [number, number][] {
  const n = samples.length / S.stride;
  const keys = keyFrames(samples);
  const want = Math.max(1, Math.round(fps * 1.5));
  if (n <= want * 4) return [[0, n]];
  return [0.15, 0.5, 0.85].map((f) => {
    const target = Math.floor(n * f);
    const start = keys.filter((k) => k <= target).pop() ?? 0;
    return [start, Math.min(n, start + want)] as [number, number];
  });
}

export interface VideoResult {
  blob: Blob;
  bitrate: number;
  codec: string;
  frames: number;
  steps: { bitrate: number; bytesPerSecond: number }[];
  passes: number;
}

// Re-encode the video to fit `targetBytes` (the whole file).
export async function reencodeToTarget(
  mod: MediaModule,
  file: Blob,
  movie: Movie,
  targetBytes: number,
  onProgress: (p: VideoProgress) => void,
  signal?: AbortSignal,
): Promise<VideoResult> {
  const track = videoTrack(movie);
  const samples = movie.samples(track.index);
  const n = samples.length / S.stride;
  if (n === 0) throw new Error("The video track is empty.");
  const seconds = track.duration / track.timescale || n / 30;
  const fps = Math.min(120, Math.max(1, n / seconds));
  const audio = movie.tracks.filter((t) => t.handler === "soun");
  const audioBytes = audio.reduce((sum, t) => sum + t.bytes, 0);
  const audioSamples = audio.reduce((sum, t) => sum + t.samples, 0);
  const budget = targetBytes - audioBytes - containerOverhead(n + audioSamples);
  if (budget <= 0) throw new Error("The target is smaller than the audio track alone.");

  const reader = new SampleReader(file);
  const clips = sampleClips(samples, fps);
  let step = 0;
  const search = await searchBitrate(
    async (bitrate) => {
      step++;
      let bytes = 0;
      let secs = 0;
      for (const [a, b] of clips) {
        const r = await run(track, samples, reader, a, b, bitrate, fps, false, (d) => onProgress({ phase: "measure", done: d, step }), signal);
        bytes += r.bytes;
        secs += r.seconds;
      }
      return bytes / Math.max(secs, 1e-3);
    },
    budget,
    seconds,
    { steps: 6 },
  );

  // Full encode; if the real size still misses the target (the sample did
  // not predict it well enough), scale the bitrate and encode once more.
  let bitrate = search.bitrate;
  let result: RunResult | undefined;
  let passes = 0;
  for (; passes < 2; passes++) {
    result = await run(track, samples, reader, 0, n, bitrate, fps, true, (d) => onProgress({ phase: "encode", done: d }), signal);
    if (result.bytes <= budget) break;
    bitrate = Math.max(50_000, Math.floor((bitrate * budget * 0.95) / result.bytes));
  }
  if (!result || !result.avcc) throw new Error("The encoder gave no H.264 configuration (avcC).");
  passes = Math.min(passes + 1, 2);

  const blob = muxVideo(mod, file, movie, track, result);
  return { blob, bitrate, codec: result.codec, frames: result.chunks.length, steps: search.steps, passes };
}

// Times for the muxer. Chunks come in decode order. If presentation times
// are not in order (B-frames), decode times are the sorted presentation
// times moved back by the largest reorder delay, so dts <= pts everywhere;
// an edit list then hides that delay.
export function decodeTimes(pts: number[]): { dts: number[]; pts: number[]; edit: number } {
  const sorted = [...pts].sort((a, b) => a - b);
  let delay = 0;
  for (let i = 0; i < pts.length; i++) delay = Math.max(delay, sorted[i] - pts[i]);
  const base = sorted[0] - delay;
  return {
    dts: sorted.map((p) => p - delay - base),
    pts: pts.map((p) => p - base),
    edit: delay > 0 ? delay : -1,
  };
}

function muxVideo(mod: MediaModule, file: Blob, movie: Movie, track: TrackInfo, r: RunResult): Blob {
  const t = decodeTimes(r.chunks.map((c) => c.pts));
  const n = r.chunks.length;
  const table = new Float64Array(n * 5);
  for (let i = 0; i < n; i++) {
    const last = Math.max(1, Math.round((r.chunks[i].duration * track.timescale) / 1e6));
    table[i * 5] = r.chunks[i].data.length;
    table[i * 5 + 1] = t.dts[i];
    table[i * 5 + 2] = t.pts[i];
    table[i * 5 + 3] = i + 1 < n ? t.dts[i + 1] - t.dts[i] : last;
    table[i * 5 + 4] = r.chunks[i].key ? 1 : 0;
  }
  const audio = movie.tracks.filter((a) => a.handler === "soun");
  const plan = planMux(
    mod,
    [
      {
        handler: "vide",
        timescale: track.timescale,
        width: track.width,
        height: track.height,
        matrix: track.matrix,
        editMediaTime: t.edit,
        entry: avc1Entry(mod, track.width, track.height, r.avcc!),
        samples: table,
      },
      ...audio.map((a) => ({ copy: a.index })),
    ],
    false,
    movie,
  );
  // Video bytes from memory; audio bytes as lazy slices of the input file.
  const parts: BlobPart[] = [plan.head as BlobPart];
  for (let i = 0; i < plan.order.length; i += 2) {
    const ti = plan.order[i];
    const si = plan.order[i + 1];
    if (ti === 0) {
      parts.push(r.chunks[si].data as BlobPart);
    } else {
      const s = movie.samples(audio[ti - 1].index);
      const k = si * S.stride;
      parts.push(file.slice(s[k + S.offset], s[k + S.offset] + s[k + S.size]));
    }
  }
  return new Blob(parts, { type: "video/mp4" });
}
