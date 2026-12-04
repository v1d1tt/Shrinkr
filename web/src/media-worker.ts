// Media worker: FLAC, MP4 remux, video re-encode and M4A jobs. It loads the
// same wasm module as the gzip worker; WebCodecs runs here too, so the page
// stays responsive during a long video job.
import type { ShrinkrFactory } from "./shrinkr-module.ts";
import { encodeM4a } from "./media/audio.ts";
import { checkFlac, encodeFlac } from "./media/flac.ts";
import type { Check, Fact, FromMedia, ToMedia } from "./media/messages.ts";
import { closeMovie, type Movie, readMovie, remuxFastStart, type TrackInfo } from "./media/mp4.ts";
import { sniffMedia } from "./media/sniff.ts";
import { targetFact } from "./media/target.ts";
import { reencodeToTarget } from "./media/video.ts";
import type { MediaModule } from "./media/wasm.ts";

let modulePromise: Promise<MediaModule> | undefined;
function loadModule(): Promise<MediaModule> {
  modulePromise ??= import("./shrinkr.mjs").then((m: { default: ShrinkrFactory }) => m.default() as Promise<MediaModule>);
  return modulePromise;
}

const jobs = new Map<number, AbortController>();
const post = (msg: FromMedia) => self.postMessage(msg);
const bytes = (n: number) => `${Math.round(n).toLocaleString("en-US")} B`;
const ratio = (a: number, b: number) => (a ? `${((b / a) * 100).toFixed(2)} %` : "n/a");
const secs = (s: number) => `${s.toFixed(2)} s`;
const baseName = (name: string) => name.replace(/\.[^.]+$/, "");

function describeTrack(t: TrackInfo): string {
  if (t.handler === "vide") return `${t.codec || t.format} ${t.width}x${t.height}, ${t.samples.toLocaleString("en-US")} frames`;
  if (t.handler === "soun") return `${t.codec || t.format} ${t.channels} ch ${t.sampleRate} Hz`;
  return t.handler;
}

// Check after compress for MP4 output: our own reader must read the new file
// back, with moov first and the same number of frames per track.
async function checkMp4(mod: MediaModule, out: Blob, want: { handler: string; samples: number }[]): Promise<Check> {
  let movie: Movie | undefined;
  try {
    movie = await readMovie(mod, out);
    const got = movie.tracks.map((t) => `${t.handler}:${t.samples}`).join(" ");
    const expected = want.map((t) => `${t.handler}:${t.samples}`).join(" ");
    const fastStart = movie.moovAt < 256;
    const ok = fastStart && got === expected;
    return {
      ok,
      word: ok ? "READS BACK" : "PROBLEM",
      detail: ok ? `our reader finds every frame; moov is at byte ${movie.moovAt}` : `expected ${expected}, read ${got}; moov at byte ${movie.moovAt}`,
    };
  } catch (e) {
    return { ok: false, word: "PROBLEM", detail: e instanceof Error ? e.message : String(e) };
  } finally {
    if (movie) closeMovie(mod, movie);
  }
}

async function run(msg: Exclude<ToMedia, { type: "cancel" }>, signal: AbortSignal): Promise<void> {
  const mod = await loadModule();
  const start = performance.now();
  const progress = (label: string) => (done: number) => post({ type: "progress", id: msg.id, label, done });

  if (msg.type === "inspect") {
    const head = new Uint8Array(await msg.file.slice(0, 64).arrayBuffer());
    const kind = sniffMedia(head);
    const facts: Fact[] = [];
    let hasVideo = false;
    let hasAudio = kind === "wav";
    if (kind === "mp4-video" || kind === "mp4-audio") {
      const movie = await readMovie(mod, msg.file);
      try {
        for (const t of movie.tracks) {
          if (t.handler !== "vide" && t.handler !== "soun") continue;
          hasVideo ||= t.handler === "vide";
          hasAudio ||= t.handler === "soun";
          facts.push({ label: t.handler === "vide" ? "Video" : "Audio", value: describeTrack(t) });
        }
        const longest = Math.max(0, ...movie.tracks.map((t) => t.duration / t.timescale));
        facts.push({ label: "Duration", value: secs(longest) });
        facts.push({ label: "moov at", value: `byte ${movie.moovAt.toLocaleString("en-US")}${movie.moovAt < 256 ? " (fast start)" : ""}` });
      } finally {
        closeMovie(mod, movie);
      }
    }
    post({ type: "inspected", id: msg.id, kind: hasVideo || kind !== "mp4-video" ? kind : "mp4-audio", facts, hasVideo, hasAudio });
    return;
  }

  if (msg.type === "flac") {
    const r = await encodeFlac(mod, msg.file, progress("Encoding FLAC"), signal);
    post({ type: "progress", id: msg.id, label: "Checking with our decoder", done: 0 });
    const ms = performance.now() - start;
    const c = await checkFlac(mod, new Uint8Array(await r.blob.arrayBuffer()), new Uint8Array(await msg.file.arrayBuffer()));
    const st = r.stats;
    post({
      type: "done",
      id: msg.id,
      blob: r.blob,
      name: `${baseName(msg.file.name)}.flac`,
      ms,
      facts: [
        { label: "Original", value: bytes(msg.file.size) },
        { label: "FLAC", value: bytes(r.bytes) },
        { label: "Ratio", value: ratio(msg.file.size, r.bytes) },
        { label: "Format", value: `${r.sampleRate} Hz, ${r.channels} ch, ${r.bits} bit` },
        { label: "Frames", value: st.frames.toLocaleString("en-US") },
        ...(r.channels === 2
          ? [{ label: "Stereo", value: `L/R ${st.stereo.independent}, L/S ${st.stereo.leftSide}, R/S ${st.stereo.rightSide}, M/S ${st.stereo.midSide}` }]
          : []),
        { label: "Subframes", value: `LPC ${st.subframes.lpc}, fixed ${st.subframes.fixed}, constant ${st.subframes.constant}, verbatim ${st.subframes.verbatim}` },
        { label: "Time", value: `${Math.round(ms)} ms` },
      ],
      check: {
        ok: c.match,
        word: c.match ? "MATCH" : "NO MATCH",
        detail: c.match ? "our decoder gives back every sample; CRCs and MD5 pass" : (c.error ?? "decoded samples differ"),
        hashes: c.match ? [{ label: "MD5 in STREAMINFO", value: c.md5 }, { label: "SHA-256 of the samples (both)", value: c.originalSha256 }] : undefined,
      },
    });
    return;
  }

  if (msg.type === "flac-check") {
    const c = await checkFlac(mod, new Uint8Array(await msg.flac.arrayBuffer()), new Uint8Array(await msg.wav.arrayBuffer()));
    post({
      type: "done",
      id: msg.id,
      ms: performance.now() - start,
      facts: [
        { label: "FLAC", value: bytes(msg.flac.size) },
        { label: "WAV", value: bytes(msg.wav.size) },
        { label: "Samples", value: c.samples.toLocaleString("en-US") },
      ],
      check: {
        ok: c.match,
        word: c.match ? "MATCH" : "NO MATCH",
        detail: c.match ? "the FLAC decodes to exactly the WAV's samples" : (c.error ?? "decoded samples differ from the WAV"),
        hashes: [
          ...(c.decodedSha256 ? [{ label: "Decoded SHA-256", value: c.decodedSha256 }] : []),
          { label: "WAV samples SHA-256", value: c.originalSha256 },
        ],
      },
    });
    return;
  }

  if (msg.type === "remux" || msg.type === "video") {
    const movie = await readMovie(mod, msg.file);
    try {
      const keep = movie.tracks.filter((t) => t.handler === "vide" || t.handler === "soun");
      let blob: Blob;
      const extra: Fact[] = [];
      // What the output must hold: every track, with these frame counts.
      const want = keep.map((t) => ({ handler: t.handler, samples: t.samples }));
      if (msg.type === "remux") {
        post({ type: "progress", id: msg.id, label: "Moving moov to the front", done: 0 });
        blob = remuxFastStart(mod, msg.file, movie);
      } else {
        const r = await reencodeToTarget(
          mod,
          msg.file,
          movie,
          msg.targetBytes,
          (p) =>
            post({ type: "progress", id: msg.id, label: p.phase === "measure" ? `Finding the bitrate (step ${p.step} of 7)` : "Encoding H.264", done: p.done }),
          signal,
        );
        blob = r.blob;
        for (const w of want) if (w.handler === "vide") w.samples = r.frames;
        extra.push(
          { label: "Target", value: targetFact(msg.targetBytes, r.blob.size) },
          { label: "Codec", value: r.codec },
          { label: "Bitrate", value: `${Math.round(r.bitrate / 1000).toLocaleString("en-US")} kbit/s` },
          { label: "Search", value: r.steps.map((s) => `${Math.round(s.bitrate / 1000)}k`).join(", ") },
          { label: "Passes", value: String(r.passes) },
        );
      }
      const ms = performance.now() - start;
      const isVideo = keep.some((t) => t.handler === "vide");
      post({
        type: "done",
        id: msg.id,
        blob,
        name: `${baseName(msg.file.name)}${msg.type === "remux" ? ".faststart" : ".small"}.${isVideo ? "mp4" : "m4a"}`,
        ms,
        facts: [
          { label: "Original", value: bytes(msg.file.size) },
          { label: "Output", value: bytes(blob.size) },
          { label: "Ratio", value: ratio(msg.file.size, blob.size) },
          ...extra,
          { label: "Time", value: `${Math.round(ms)} ms` },
        ],
        check: await checkMp4(mod, blob, want),
      });
    } finally {
      closeMovie(mod, movie);
    }
    return;
  }

  // m4a
  const head = new Uint8Array(await msg.file.slice(0, 64).arrayBuffer());
  const kind = sniffMedia(head);
  const movie = kind === "wav" ? undefined : await readMovie(mod, msg.file);
  try {
    const r = await encodeM4a(mod, msg.file, movie, msg.bitrate, progress("Encoding audio"), signal);
    const ms = performance.now() - start;
    const out = r.blob;
    const checked = await readMovie(mod, out).then(
      (m) => {
        const t = m.tracks[0];
        closeMovie(mod, m);
        return { ok: m.moovAt < 256 && !!t, word: "READS BACK", detail: `our reader finds ${t?.samples ?? 0} ${r.codec.toUpperCase()} frames; moov at byte ${m.moovAt}` };
      },
      (e: Error) => ({ ok: false, word: "PROBLEM", detail: e.message }),
    );
    post({
      type: "done",
      id: msg.id,
      blob: out,
      name: `${baseName(msg.file.name)}.m4a`,
      ms,
      facts: [
        { label: "Original", value: bytes(msg.file.size) },
        { label: "M4A", value: bytes(out.size) },
        { label: "Ratio", value: ratio(msg.file.size, out.size) },
        { label: "Codec", value: `${r.codec === "aac" ? "AAC-LC" : "Opus"}, ${Math.round(r.bitrate / 1000)} kbit/s` },
        { label: "Format", value: `${r.sampleRate} Hz, ${r.channels} ch, ${secs(r.seconds)}` },
        { label: "Time", value: `${Math.round(ms)} ms` },
      ],
      check: checked,
    });
  } finally {
    if (movie) closeMovie(mod, movie);
  }
}

self.onmessage = (event: MessageEvent<ToMedia>) => {
  const msg = event.data;
  if (msg.type === "cancel") {
    jobs.get(msg.id)?.abort();
    return;
  }
  const controller = new AbortController();
  jobs.set(msg.id, controller);
  run(msg, controller.signal)
    .catch((e: unknown) => {
      const aborted = controller.signal.aborted;
      post({ type: "error", id: msg.id, message: aborted ? "Cancelled." : e instanceof Error ? e.message : String(e) });
    })
    .finally(() => jobs.delete(msg.id));
};
