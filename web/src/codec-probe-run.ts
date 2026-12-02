// WebCodecs probe: what this browser can really encode and decode. It runs in
// the page and in a worker (jobs run in a worker), and for each codec it does
// a real encode and decode, not only isConfigSupported().

export interface ProbeLine {
  name: string;
  ok: boolean;
  detail: string;
}

const W = 320;
const H = 240;
const FRAMES = 30;

// The step each check is on, so a check that hangs can say where.
let stage = "";

function has(name: string): boolean {
  return name in globalThis;
}

async function videoRoundTrip(codec: string, latencyMode: LatencyMode = "quality"): Promise<ProbeLine> {
  const name = `video ${codec} ${latencyMode}`;
  const config: VideoEncoderConfig = { codec, width: W, height: H, bitrate: 500_000, framerate: 30, latencyMode, avc: { format: "avc" } };
  stage = "VideoEncoder.isConfigSupported";
  const support = await VideoEncoder.isConfigSupported(config);
  if (!support.supported) return { name, ok: false, detail: "encoder config not supported" };

  stage = "VideoEncoder.configure";
  const chunks: EncodedVideoChunk[] = [];
  let description: AllowSharedBufferSource | undefined;
  let encError = "";
  const enc = new VideoEncoder({
    output: (chunk, meta) => {
      chunks.push(chunk);
      if (meta?.decoderConfig?.description) description = meta.decoderConfig.description;
    },
    error: (e) => (encError = e.message),
  });
  enc.configure(config);
  const canvas = new OffscreenCanvas(W, H);
  const ctx = canvas.getContext("2d")!;
  stage = "VideoEncoder.encode (OffscreenCanvas frames)";
  for (let i = 0; i < FRAMES; i++) {
    ctx.fillStyle = `rgb(${i * 8}, 80, ${255 - i * 8})`;
    ctx.fillRect(0, 0, W, H);
    ctx.fillStyle = "white";
    ctx.fillRect(i * 8, 100, 40, 40);
    const frame = new VideoFrame(canvas, { timestamp: (i * 1_000_000) / 30 });
    enc.encode(frame, { keyFrame: i === 0 });
    frame.close();
  }
  stage = "VideoEncoder.flush";
  await enc.flush();
  enc.close();
  if (encError) return { name, ok: false, detail: `encode error: ${encError}` };
  const bytes = chunks.reduce((n, c) => n + c.byteLength, 0);
  if (!description) return { name, ok: false, detail: `${chunks.length} chunks, ${bytes} B, but no avcC description` };

  let decoded = 0;
  let decError = "";
  const dec = new VideoDecoder({
    output: (f) => {
      decoded++;
      f.close();
    },
    error: (e) => (decError = e.message),
  });
  stage = "VideoDecoder.configure and decode";
  dec.configure({ codec, codedWidth: W, codedHeight: H, description });
  for (const c of chunks) dec.decode(c);
  stage = "VideoDecoder.flush";
  await dec.flush();
  dec.close();
  const ok = !decError && decoded === FRAMES;
  return { name, ok, detail: `encoded ${chunks.length} chunks (${bytes} B), decoded ${decoded}/${FRAMES}${decError ? `, decode error: ${decError}` : ""}` };
}

async function audioRoundTrip(codec: string): Promise<ProbeLine> {
  const name = `audio ${codec}`;
  const sampleRate = 48_000;
  const config: AudioEncoderConfig = { codec, sampleRate, numberOfChannels: 2, bitrate: 128_000 };
  stage = "AudioEncoder.isConfigSupported";
  const support = await AudioEncoder.isConfigSupported(config);
  if (!support.supported) return { name, ok: false, detail: "encoder config not supported" };

  const chunks: EncodedAudioChunk[] = [];
  let description: AllowSharedBufferSource | undefined;
  let encError = "";
  const enc = new AudioEncoder({
    output: (chunk, meta) => {
      chunks.push(chunk);
      if (meta?.decoderConfig?.description) description = meta.decoderConfig.description;
    },
    error: (e) => (encError = e.message),
  });
  stage = "AudioEncoder.configure and encode";
  enc.configure(config);
  // One second of a 440 Hz sine, planar float, in 10 parts.
  const part = sampleRate / 10;
  for (let p = 0; p < 10; p++) {
    const data = new Float32Array(part * 2);
    for (let i = 0; i < part; i++) {
      const v = 0.3 * Math.sin((2 * Math.PI * 440 * (p * part + i)) / sampleRate);
      data[i] = v;
      data[part + i] = v;
    }
    const audio = new AudioData({ format: "f32-planar", sampleRate, numberOfFrames: part, numberOfChannels: 2, timestamp: (p * 1_000_000) / 10, data });
    enc.encode(audio);
    audio.close();
  }
  stage = "AudioEncoder.flush";
  await enc.flush();
  enc.close();
  if (encError) return { name, ok: false, detail: `encode error: ${encError}` };
  const bytes = chunks.reduce((n, c) => n + c.byteLength, 0);

  let frames = 0;
  let decError = "";
  const dec = new AudioDecoder({
    output: (a) => {
      frames += a.numberOfFrames;
      a.close();
    },
    error: (e) => (decError = e.message),
  });
  const descBytes = description ? (ArrayBuffer.isView(description) ? new Uint8Array(description.buffer, description.byteOffset, description.byteLength) : new Uint8Array(description)) : undefined;
  const descText = descBytes ? `${descBytes.length} B: ${Array.from(descBytes.subarray(0, 12), (b) => b.toString(16).padStart(2, "0")).join(" ")}` : "none";
  stage = `AudioDecoder.configure and decode (encoder description ${descText})`;
  // AAC with no description from the encoder: build AudioSpecificConfig
  // for AAC-LC, 48 kHz, stereo (object type 2, rate index 3, 2 channels).
  if (!description && codec.startsWith("mp4a")) description = new Uint8Array([0x11, 0x90]);
  dec.configure({ codec, sampleRate, numberOfChannels: 2, description });
  for (const c of chunks) dec.decode(c);
  stage = "AudioDecoder.flush";
  await dec.flush();
  dec.close();
  const ok = !decError && frames > 0;
  return {
    name,
    ok,
    detail: `encoded ${chunks.length} chunks (${bytes} B), description ${description ? "yes" : "no"}, decoded ${frames} frames${decError ? `, decode error: ${decError}` : ""}`,
  };
}

// Each check gets 10 s; a check that hangs reports the step it hung on.
async function guard(name: string, run: () => Promise<ProbeLine>): Promise<ProbeLine> {
  stage = "start";
  let timer: ReturnType<typeof setTimeout> | undefined;
  const timeout = new Promise<ProbeLine>((resolve) => {
    timer = setTimeout(() => resolve({ name, ok: false, detail: `no answer after 10 s, at: ${stage}` }), 10_000);
  });
  try {
    return await Promise.race([run(), timeout]);
  } catch (e) {
    return { name, ok: false, detail: `threw at ${stage}: ${e instanceof Error ? e.message : String(e)}` };
  } finally {
    clearTimeout(timer);
  }
}

// Calls `onLine` with each result as soon as it is known.
export async function runProbe(onLine: (l: ProbeLine) => void): Promise<void> {
  for (const api of ["VideoEncoder", "VideoDecoder", "AudioEncoder", "AudioDecoder", "VideoFrame", "AudioData", "OffscreenCanvas"]) {
    onLine({ name: api, ok: has(api), detail: has(api) ? "present" : "missing" });
  }
  if (has("VideoEncoder") && has("OffscreenCanvas")) {
    for (const codec of ["avc1.42E01F", "avc1.4D401F", "avc1.640028"]) {
      for (const mode of ["quality", "realtime"] as const) onLine(await guard(`video ${codec} ${mode}`, () => videoRoundTrip(codec, mode)));
    }
  }
  if (has("AudioEncoder")) {
    for (const codec of ["mp4a.40.2", "opus"]) onLine(await guard(`audio ${codec}`, () => audioRoundTrip(codec)));
  }
}
