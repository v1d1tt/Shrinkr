// The media tab: WAV -> FLAC or M4A, FLAC check, MP4 fast start or
// re-encode to a target size, M4A re-encode. Every job runs in the media
// worker; the type comes from the file's first bytes.
import type { Fact, FromMedia, MediaJob, ToMedia } from "./media/messages.ts";
import type { MediaKind } from "./media/sniff.ts";
import { saveMediaHandoff, takeMediaHandoff } from "./handoff.ts";

type ExtensionApi = { runtime: { getURL(path: string): string }; tabs: { create(o: { url: string }): unknown } };

type Mode = "flac" | "m4a" | "flac-check" | "remux" | "video";

interface ModeSpec {
  mode: Mode;
  label: string;
  knob?: "bitrate" | "target";
}

const MODES: Record<MediaKind, ModeSpec[]> = {
  wav: [
    { mode: "flac", label: "FLAC, lossless" },
    { mode: "m4a", label: "M4A, lossy", knob: "bitrate" },
  ],
  flac: [{ mode: "flac-check", label: "Check against the original WAV" }],
  "mp4-video": [
    { mode: "remux", label: "Fast start, lossless (no re-encode)" },
    { mode: "video", label: "Re-encode H.264 to a size", knob: "target" },
  ],
  "mp4-audio": [
    { mode: "remux", label: "Fast start, lossless (no re-encode)" },
    { mode: "m4a", label: "Re-encode audio", knob: "bitrate" },
  ],
  other: [],
};

const $ = <T extends HTMLElement>(id: string) => document.getElementById(id) as T;

function fillFacts(dl: HTMLElement, facts: Fact[]): void {
  dl.replaceChildren(
    ...facts.flatMap(({ label, value }) => {
      const dt = document.createElement("dt");
      dt.textContent = label;
      const dd = document.createElement("dd");
      dd.textContent = value;
      return [dt, dd];
    }),
  );
  dl.hidden = facts.length === 0;
}

function onFile(label: HTMLLabelElement, input: HTMLInputElement, use: (f: File) => void): void {
  input.addEventListener("change", () => input.files?.[0] && use(input.files[0]));
  label.addEventListener("dragover", (e) => {
    e.preventDefault();
    label.classList.add("over");
  });
  label.addEventListener("dragleave", () => label.classList.remove("over"));
  label.addEventListener("drop", (e) => {
    e.preventDefault();
    label.classList.remove("over");
    const f = e.dataTransfer?.files[0];
    if (f) use(f);
  });
}

function fileLine(el: HTMLElement, f: File): void {
  const strong = document.createElement("strong");
  strong.textContent = f.name;
  const size = document.createElement("span");
  size.textContent = ` ${f.size.toLocaleString("en-US")} B`;
  el.replaceChildren(strong, size);
}

export function initMediaPanel({ inTab, ext }: { inTab: boolean; ext: ExtensionApi | undefined }): void {
  const worker = new Worker(new URL("media-worker.js", import.meta.url), { type: "module" });
  const runBtn = $<HTMLButtonElement>("media-run");
  const download = $<HTMLAnchorElement>("media-download");
  const status = $<HTMLParagraphElement>("media-status");
  const bar = $<HTMLProgressElement>("media-bar");
  const modes = $<HTMLFieldSetElement>("media-modes");
  const hasVideoCodecs = typeof VideoEncoder !== "undefined" && typeof VideoDecoder !== "undefined";
  const hasAudioCodecs = typeof AudioEncoder !== "undefined";

  let file: File | undefined;
  let wav: File | undefined;
  let kind: MediaKind = "other";
  let jobId = 0;
  let running = 0;
  let url: string | undefined;
  // A video job handed over from the popup: start it once the file is read.
  let autoStart: number | undefined;

  const selected = (): ModeSpec | undefined => {
    const v = modes.querySelector<HTMLInputElement>("input[name=media-mode]:checked")?.value;
    return MODES[kind].find((m) => m.mode === v);
  };

  function clearResult(): void {
    $("media-result").hidden = true;
    $("media-preview").replaceChildren();
    $("media-hashes").replaceChildren();
    if (url) URL.revokeObjectURL(url);
    url = undefined;
    download.removeAttribute("href");
    download.setAttribute("aria-disabled", "true");
    download.textContent = "download";
  }

  function refresh(): void {
    const m = selected();
    const needsTab = m?.mode === "video" && !inTab && !!ext;
    $("media-tab-note").hidden = !needsTab;
    $("drop-media-wav").hidden = m?.mode !== "flac-check";
    if (running) {
      runBtn.textContent = "cancel";
      runBtn.disabled = false;
    } else {
      runBtn.textContent = needsTab ? "run in tab ↗" : m?.mode === "flac-check" ? "check" : "compress";
      runBtn.disabled = !file || !m || (m.mode === "flac-check" && !wav);
    }
  }

  function renderModes(): void {
    const specs = MODES[kind];
    modes.replaceChildren(modes.querySelector("legend")!);
    specs.forEach((spec, i) => {
      const label = document.createElement("label");
      const radio = document.createElement("input");
      radio.type = "radio";
      radio.name = "media-mode";
      radio.value = spec.mode;
      radio.checked = i === 0;
      const missing = (spec.mode === "video" && !hasVideoCodecs) || (spec.mode === "m4a" && !hasAudioCodecs);
      radio.disabled = missing;
      radio.addEventListener("change", refresh);
      label.append(radio, ` ${spec.label}${missing ? " (no WebCodecs encoder in this browser)" : ""}`);
      if (spec.knob === "bitrate") {
        const knob = document.createElement("span");
        knob.className = "knob";
        const select = document.createElement("select");
        select.id = "media-bitrate";
        select.setAttribute("aria-label", "Audio bitrate");
        for (const k of [64, 96, 128, 160, 192, 256]) select.add(new Option(`${k} kbit/s`, String(k * 1000), k === 128, k === 128));
        knob.append(select);
        label.append(knob);
      } else if (spec.knob === "target") {
        const knob = document.createElement("span");
        knob.className = "knob";
        const input = document.createElement("input");
        input.type = "number";
        input.id = "media-target";
        input.min = "0.1";
        input.step = "0.1";
        input.value = file ? (file.size / 2 / 1e6).toFixed(1) : "10";
        input.setAttribute("aria-label", "Target size in MB");
        knob.append(input, "MB");
        label.append(knob);
      }
      modes.append(label);
    });
    modes.hidden = specs.length === 0;
  }

  const post = (job: MediaJob) => {
    running = ++jobId;
    worker.postMessage({ ...job, id: running } as ToMedia);
    refresh();
  };

  function pick(f: File): void {
    if (running) worker.postMessage({ type: "cancel", id: running } as ToMedia);
    running = 0;
    file = f;
    wav = undefined;
    kind = "other";
    fileLine($("media-line"), f);
    $("media-wav-line").textContent = "Drop the WAV this FLAC came from, or click to pick it.";
    clearResult();
    fillFacts($("media-info"), []);
    modes.hidden = true;
    status.textContent = "Reading the file…";
    post({ type: "inspect", file: f });
  }
  onFile($<HTMLLabelElement>("drop-media"), $<HTMLInputElement>("file-media"), (f) => {
    autoStart = undefined;
    pick(f);
  });

  onFile($<HTMLLabelElement>("drop-media-wav"), $<HTMLInputElement>("file-media-wav"), (f) => {
    // A new WAV drops a check in flight: its result would be for the old WAV.
    if (running) worker.postMessage({ type: "cancel", id: running } as ToMedia);
    running = 0;
    bar.hidden = true;
    status.textContent = "";
    wav = f;
    fileLine($("media-wav-line"), f);
    clearResult();
    refresh();
  });

  runBtn.addEventListener("click", () => {
    if (running) {
      worker.postMessage({ type: "cancel", id: running } as ToMedia);
      return;
    }
    const m = selected();
    if (!file || !m) return;
    if (m.mode === "video" && !inTab && ext) {
      // A popup stops when it loses focus: hand the file to a tab, run there.
      const targetBytes = Math.floor(Number($<HTMLInputElement>("media-target").value) * 1e6);
      void saveMediaHandoff({ file, targetBytes }).then(() => {
        void ext.tabs.create({ url: ext.runtime.getURL("popup.html?view=tab&job=media#media") });
        window.close();
      });
      return;
    }
    clearResult();
    bar.value = 0;
    bar.hidden = false;
    if (m.mode === "flac") post({ type: "flac", file });
    else if (m.mode === "flac-check" && wav) post({ type: "flac-check", flac: file, wav });
    else if (m.mode === "remux") post({ type: "remux", file });
    else if (m.mode === "m4a") post({ type: "m4a", file, bitrate: Number($<HTMLSelectElement>("media-bitrate").value) });
    else if (m.mode === "video") {
      const mb = Number($<HTMLInputElement>("media-target").value);
      if (!(mb > 0)) {
        status.textContent = "Enter a target size in MB.";
        bar.hidden = true;
        return;
      }
      post({ type: "video", file, targetBytes: Math.floor(mb * 1e6) });
    }
  });

  worker.onmessage = (event: MessageEvent<FromMedia>) => {
    const msg = event.data;
    if (msg.id !== running) return; // an older job whose file was replaced
    if (msg.type === "progress") {
      status.textContent = `${msg.label}…`;
      bar.value = msg.done;
      return;
    }
    running = 0;
    bar.hidden = true;
    if (msg.type === "error") {
      status.textContent = `Error: ${msg.message}`;
    } else if (msg.type === "inspected") {
      kind = msg.kind;
      status.textContent = kind === "other" ? "Not a WAV, FLAC, MP4 or M4A file." : "";
      fillFacts($("media-info"), msg.facts);
      renderModes();
      if (autoStart !== undefined && kind === "mp4-video") {
        modes.querySelector<HTMLInputElement>("input[value=video]")!.checked = true;
        $<HTMLInputElement>("media-target").value = String(autoStart / 1e6);
        autoStart = undefined;
        refresh();
        runBtn.click();
        return;
      }
    } else if (msg.type === "done") {
      status.textContent = "";
      showDone(msg);
    }
    refresh();
  };

  if (inTab && new URLSearchParams(location.search).get("job") === "media") {
    void takeMediaHandoff().then((h) => {
      if (!h) {
        status.textContent = "The file did not arrive from the popup. Pick it again here.";
        return;
      }
      autoStart = h.targetBytes;
      fileLine($("media-line"), h.file);
      pick(h.file);
    });
  }

  function showDone(msg: Extract<FromMedia, { type: "done" }>): void {
    fillFacts($("media-facts"), msg.facts);
    const verdict = $("media-verdict");
    verdict.hidden = !msg.check;
    if (msg.check) {
      verdict.querySelector("b")!.textContent = msg.check.word;
      verdict.querySelector("span")!.textContent = msg.check.detail;
      verdict.classList.toggle("bad", !msg.check.ok);
      $("media-hashes").replaceChildren(
        ...(msg.check.hashes ?? []).map((h) => {
          const p = document.createElement("p");
          p.className = "hash";
          const b = document.createElement("b");
          b.textContent = h.value;
          p.append(h.label, document.createElement("br"), b);
          return p;
        }),
      );
    }
    if (msg.blob && msg.name) {
      url = URL.createObjectURL(msg.blob);
      // A player under the result: the quickest proof that the file plays here.
      const player = document.createElement(msg.blob.type.startsWith("video") ? "video" : "audio");
      player.controls = true;
      player.preload = "metadata";
      player.src = url;
      $("media-preview").replaceChildren(player);
      download.href = url;
      download.download = msg.name;
      download.textContent = `download .${msg.name.split(".").pop()}`;
      download.setAttribute("aria-disabled", "false");
    }
    $("media-result").hidden = false;
  }
}
