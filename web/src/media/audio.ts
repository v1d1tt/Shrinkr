// Audio -> M4A: the browser's AAC or Opus encoder (WebCodecs), whichever it
// offers, and our muxer. Input: a WAV file, or the audio track of an MP4/M4A.
import { cString, type MediaModule, withBytes } from "./wasm.ts";
import { type Movie, mp4aEntry, opusEntry, planMux, S, SampleReader, type TrackInfo } from "./mp4.ts";

export interface AudioResult {
  blob: Blob;
  codec: "aac" | "opus";
  bitrate: number;
  sampleRate: number;
  channels: number;
  seconds: number;
}

interface Source {
  sampleRate: number;
  channels: number;
  seconds: number;
  // Feeds every AudioData to `sink`, in order; reports progress 0..1.
  pump(sink: (a: AudioData) => void, onProgress: (d: number) => void, signal?: AbortSignal): Promise<void>;
}

// ---- Sources --------------------------------------------------------------------

function wavSource(mod: MediaModule, file: Blob, head: Uint8Array): Source {
  const job = withBytes(mod, head, (p) => mod._sh_flac_create(p, head.length, file.size));
  if (job === 0) throw new Error("Out of memory");
  const error = cString(mod, mod._sh_flac_error(job));
  const info = {
    start: mod._sh_flac_data_offset(job),
    size: mod._sh_flac_data_size(job),
    rate: mod._sh_flac_rate(job),
    channels: mod._sh_flac_channels(job),
    bits: mod._sh_flac_bits(job),
  };
  mod._sh_flac_destroy(job);
  if (error) throw new Error(error);
  const bytes = info.bits / 8;
  const frameBytes = bytes * info.channels;
  const frames = info.size / frameBytes;
  return {
    sampleRate: info.rate,
    channels: info.channels,
    seconds: frames / info.rate,
    async pump(sink, onProgress, signal) {
      const perPart = info.rate; // one second per AudioData
      for (let f = 0; f < frames; f += perPart) {
        signal?.throwIfAborted();
        const count = Math.min(perPart, frames - f);
        const at = info.start + f * frameBytes;
        const pcm = new Uint8Array(await file.slice(at, at + count * frameBytes).arrayBuffer());
        const v = new DataView(pcm.buffer);
        const planar = new Float32Array(count * info.channels);
        for (let i = 0; i < count; i++) {
          for (let c = 0; c < info.channels; c++) {
            const p = (i * info.channels + c) * bytes;
            let x: number;
            if (bytes === 1) x = (pcm[p] - 128) / 128;
            else if (bytes === 2) x = v.getInt16(p, true) / 32768;
            else x = ((pcm[p] | (pcm[p + 1] << 8) | (pcm[p + 2] << 16)) << 8 >> 8) / 8388608;
            planar[c * count + i] = x;
          }
        }
        sink(new AudioData({ format: "f32-planar", sampleRate: info.rate, numberOfFrames: count, numberOfChannels: info.channels, timestamp: Math.round((f * 1e6) / info.rate), data: planar }));
        onProgress((f + count) / frames);
      }
    },
  };
}

// dOps (MP4, big-endian) -> OpusHead (Ogg, little-endian), the description
// WebCodecs expects for Opus.
export function dopsToOpusHead(dops: Uint8Array): Uint8Array {
  const out = new Uint8Array(19 + Math.max(0, dops.length - 11));
  out.set([..."OpusHead"].map((c) => c.charCodeAt(0)), 0);
  out[8] = 1;
  out[9] = dops[1];
  out[10] = dops[3];
  out[11] = dops[2];
  out.set([dops[7], dops[6], dops[5], dops[4]], 12);
  out[16] = dops[9];
  out[17] = dops[8];
  out[18] = dops[10];
  out.set(dops.subarray(11), 19);
  return out;
}

function trackSource(file: Blob, movie: Movie, track: TrackInfo): Source {
  const samples = movie.samples(track.index);
  const n = samples.length / S.stride;
  if (!track.codec) throw new Error(`Shrinkr cannot decode ${track.format} audio.`);
  const description = track.codec === "opus" ? dopsToOpusHead(new Uint8Array(track.config)) : track.config.length ? new Uint8Array(track.config) : undefined;
  return {
    sampleRate: track.sampleRate,
    channels: track.channels,
    seconds: track.duration / track.timescale,
    async pump(sink, onProgress, signal) {
      const config: AudioDecoderConfig = { codec: track.codec, sampleRate: track.sampleRate, numberOfChannels: track.channels, description };
      if (!(await AudioDecoder.isConfigSupported(config)).supported) throw new Error(`This browser cannot decode ${track.codec}.`);
      let failure: Error | undefined;
      const decoder = new AudioDecoder({ output: sink, error: (e) => (failure = e instanceof Error ? e : new Error(String(e))) });
      decoder.configure(config);
      const reader = new SampleReader(file);
      try {
        for (let i = 0; i < n; i++) {
          signal?.throwIfAborted();
          if (failure) throw failure;
          const k = i * S.stride;
          decoder.decode(
            new EncodedAudioChunk({
              type: "key",
              timestamp: Math.round((samples[k + S.cts] * 1e6) / track.timescale),
              duration: Math.round((samples[k + S.duration] * 1e6) / track.timescale),
              data: await reader.read(samples[k + S.offset], samples[k + S.size]),
            }),
          );
          while (decoder.decodeQueueSize > 32) await new Promise((r) => setTimeout(r, 0));
          if (i % 200 === 0) onProgress(i / n);
        }
        await decoder.flush();
        if (failure) throw failure;
      } finally {
        if (decoder.state !== "closed") decoder.close();
      }
    },
  };
}

// ---- Encode -------------------------------------------------------------------

async function pickCodec(sampleRate: number, channels: number, bitrate: number): Promise<{ kind: "aac" | "opus"; config: AudioEncoderConfig }> {
  const tries: { kind: "aac" | "opus"; config: AudioEncoderConfig }[] = [
    { kind: "aac", config: { codec: "mp4a.40.2", sampleRate, numberOfChannels: channels, bitrate } },
    { kind: "opus", config: { codec: "opus", sampleRate, numberOfChannels: channels, bitrate } },
  ];
  for (const t of tries) {
    if (typeof AudioEncoder === "undefined") break;
    if ((await AudioEncoder.isConfigSupported(t.config)).supported) return t;
  }
  throw new Error(`This browser has no AAC or Opus encoder for ${channels} channels at ${sampleRate} Hz.`);
}

export async function encodeM4a(
  mod: MediaModule,
  file: Blob,
  movie: Movie | undefined,
  bitrate: number,
  onProgress: (d: number) => void,
  signal?: AbortSignal,
): Promise<AudioResult> {
  let source: Source;
  if (movie) {
    const track = movie.tracks.find((t) => t.handler === "soun");
    if (!track) throw new Error("The file has no audio track.");
    source = trackSource(file, movie, track);
  } else {
    source = wavSource(mod, file, new Uint8Array(await file.slice(0, 1 << 20).arrayBuffer()));
  }
  const { kind, config } = await pickCodec(source.sampleRate, source.channels, bitrate);
  // Opus in MP4 always uses a 48 kHz timescale; AAC uses the sample rate.
  const timescale = kind === "opus" ? 48_000 : source.sampleRate;

  const chunks: { data: Uint8Array; ts: number; dur: number }[] = [];
  let description: Uint8Array | undefined;
  let failure: Error | undefined;
  const encoder = new AudioEncoder({
    output: (chunk, meta) => {
      const data = new Uint8Array(chunk.byteLength);
      chunk.copyTo(data);
      chunks.push({ data, ts: chunk.timestamp, dur: chunk.duration ?? 0 });
      const d = meta?.decoderConfig?.description;
      if (d && !description) description = ArrayBuffer.isView(d) ? new Uint8Array(d.buffer, d.byteOffset, d.byteLength).slice() : new Uint8Array(d as ArrayBuffer).slice();
    },
    error: (e) => (failure = e instanceof Error ? e : new Error(String(e))),
  });
  encoder.configure(config);
  try {
    await source.pump(
      (a) => {
        encoder.encode(a);
        a.close();
      },
      onProgress,
      signal,
    );
    await encoder.flush();
    if (failure) throw failure;
  } finally {
    if (encoder.state !== "closed") encoder.close();
  }
  if (chunks.length === 0) throw new Error("The encoder gave no audio.");

  const first = chunks[0].ts;
  const table = new Float64Array(chunks.length * 5);
  for (let i = 0; i < chunks.length; i++) {
    const t = Math.round(((chunks[i].ts - first) * timescale) / 1e6);
    const next = i + 1 < chunks.length ? Math.round(((chunks[i + 1].ts - first) * timescale) / 1e6) : t + Math.round((chunks[i].dur * timescale) / 1e6);
    table.set([chunks[i].data.length, t, t, Math.max(1, next - t), 1], i * 5);
  }
  const entry = kind === "aac" ? mp4aEntry(mod, source.channels, source.sampleRate, description, bitrate) : opusEntry(mod, source.channels, description);
  const plan = planMux(mod, [{ handler: "soun", timescale, editMediaTime: -1, entry, samples: table }], true);
  const parts: BlobPart[] = [plan.head as BlobPart];
  for (let i = 0; i < plan.order.length; i += 2) parts.push(chunks[plan.order[i + 1]].data as BlobPart);
  return {
    blob: new Blob(parts, { type: "audio/mp4" }),
    codec: kind,
    bitrate,
    sampleRate: source.sampleRate,
    channels: source.channels,
    seconds: source.seconds,
  };
}
