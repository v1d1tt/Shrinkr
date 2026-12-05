// The Shrinkr page. Runs in the toolbar popup or, after "open in tab", in a
// full tab. It never compresses or decodes anything itself: the worker does.
import type { FromWorker, Output, ToWorker } from "./messages.ts";
import type { VerifyResult } from "./verify.ts";
import { type ExtensionApi, fileTarget, filesTarget, fillFacts } from "./dom.ts";
import { flags } from "./flags.ts";
import { clearStaleHandoffs, saveHandoff, takeHandoff } from "./handoff.ts";
import { initImagePanel } from "./image-panel.ts";
import { type GzMode, needsTab } from "./jobs.ts";
import { accepts, type JobEvent, type JobState, next, view } from "./job-state.ts";
import { initMediaPanel } from "./media-panel.ts";
import {
  describeGzip,
  formatBytes,
  formatCrc32,
  formatMs,
  formatRatio,
  hexBytes,
  outputName,
  verdict,
} from "./format.ts";

const ext: ExtensionApi | undefined =
  (globalThis as { browser?: ExtensionApi }).browser ?? (globalThis as { chrome?: ExtensionApi }).chrome;

const $ = <T extends HTMLElement>(id: string) => document.getElementById(id) as T;

// A file handed to a tab that never took it must not stay on disk. A fresh
// hand-off (this tab's own) is younger than the limit and is kept.
void clearStaleHandoffs();

// ---- Open in tab ---------------------------------------------------------
const openTab = $<HTMLButtonElement>("open-tab");
const inTab = new URLSearchParams(location.search).get("view") === "tab";
document.body.classList.toggle("in-tab", inTab);
openTab.hidden = inTab || !ext;
async function moveToTab(): Promise<void> {
  await ext?.tabs.create({ url: ext.runtime.getURL("popup.html?view=tab") });
  window.close();
}
openTab.addEventListener("click", moveToTab);
// A build with alwaysTab has no popup at all: its manifest drops
// default_popup and background.ts opens the tab. (Moving from a popup to a
// tab at load left both open in Safari, where window.close() does not close
// the popup.)
openTab.hidden ||= flags.alwaysTab;

// ---- Tabs -----------------------------------------------------------------
const tabs = [
  $<HTMLButtonElement>("tab-compress"),
  $<HTMLButtonElement>("tab-verify"),
  $<HTMLButtonElement>("tab-image"),
  $<HTMLButtonElement>("tab-media"),
];
function selectTab(index: number): void {
  tabs.forEach((tab, i) => {
    const on = i === index;
    tab.setAttribute("aria-selected", String(on));
    tab.tabIndex = on ? 0 : -1;
    $(tab.getAttribute("aria-controls")!).hidden = !on;
  });
}
tabs.forEach((tab, i) => {
  tab.addEventListener("click", () => selectTab(i));
  tab.addEventListener("keydown", (e) => {
    if (e.key === "ArrowRight" || e.key === "ArrowLeft") {
      const next = (i + (e.key === "ArrowRight" ? 1 : tabs.length - 1)) % tabs.length;
      selectTab(next);
      tabs[next].focus();
    }
  });
});

// The image tab: a tab opened for a long image job lands on it (#image).
if (location.hash === "#image") selectTab(tabs.indexOf($<HTMLButtonElement>("tab-image")));
initImagePanel({ inTab, ext });
// The media tab opens a full tab at #media for video jobs.
if (location.hash === "#media") selectTab(tabs.indexOf($<HTMLButtonElement>("tab-media")));
initMediaPanel({ inTab, ext });

// ---- Shared helpers ---------------------------------------------------------
const worker = new Worker(new URL("worker.js", import.meta.url), { type: "module" });
let jobId = 0;

function showVerdict(el: HTMLElement, r: VerifyResult, selfCheck: boolean): void {
  const v = verdict(r, selfCheck);
  el.querySelector("b")!.textContent = v.word;
  el.querySelector("span")!.textContent = v.detail;
  el.classList.toggle("bad", !r.match);
}

function showHash(el: HTMLElement, label: string, hash: string | undefined): void {
  el.hidden = !hash;
  if (!hash) return;
  const b = document.createElement("b");
  b.textContent = hash;
  el.replaceChildren(label, document.createElement("br"), b);
}

// ---- Compress -------------------------------------------------------------
const fileInput = $<HTMLInputElement>("file");
const compressBtn = $<HTMLButtonElement>("compress");
const downloads = {
  gz: $<HTMLAnchorElement>("download"),
  shr: $<HTMLAnchorElement>("download-shr"),
  zip: $<HTMLAnchorElement>("download-zip"),
};
const status = $<HTMLParagraphElement>("status");
// The compress job's state (job-state.ts): its input is the picked files.
// After a result, the button starts new files instead of compressing the
// same files again.
let compress: JobState<File[]> = { kind: "empty" };
let compressMode: GzMode = "fast"; // the mode of the job in flight
const downloadUrls: string[] = [];

function setCompress(e: JobEvent<File[]>): void {
  compress = next(compress, e);
  const v = view(compress, { afterDone: "new file" });
  compressBtn.textContent = v.label === "new file" ? "new file" : "compress";
  compressBtn.disabled = v.disabled;
  $("again-hint").hidden = compress.kind !== "done";
}

const modeHints: Record<GzMode, string> = {
  fast: "lazy matching",
  max: "optimal parse",
};
function selectedMode(): GzMode {
  return document.querySelector<HTMLInputElement>('input[name="mode"]:checked')?.value === "max" ? "max" : "fast";
}
function setMode(mode: GzMode): void {
  document.querySelector<HTMLInputElement>(`input[name="mode"][value="${mode}"]`)!.checked = true;
  $("mode-hint").textContent = modeHints[mode];
}
document.querySelectorAll<HTMLInputElement>('input[name="mode"]').forEach((radio) =>
  radio.addEventListener("change", () => {
    setMode(selectedMode());
    if (compress.kind === "done" || compress.kind === "failed") clearResult();
    setCompress({ type: "settings" });
  }),
);

function clearResult(): void {
  $("result").hidden = true;
  status.textContent = "";
  for (const url of downloadUrls.splice(0)) URL.revokeObjectURL(url);
  for (const a of Object.values(downloads)) {
    a.removeAttribute("href");
    a.setAttribute("aria-disabled", "true");
  }
}

const totalSize = (files: File[]) => files.reduce((n, f) => n + f.size, 0);

function pickFiles(files: File[]): void {
  $("drop-hint").hidden = true;
  $("file-line").hidden = false;
  $("file-name").textContent = files.length === 1 ? files[0].name : `${files.length} files`;
  $("file-size").textContent = formatBytes(totalSize(files));
  clearResult();
  setCompress({ type: "input", input: files }); // drops a job in flight
}
filesTarget($<HTMLLabelElement>("drop"), fileInput, pickFiles);

async function startCompress(files: File[], mode: GzMode): Promise<void> {
  clearResult();
  const id = ++jobId;
  setCompress({ type: "start", id });
  compressMode = mode;
  status.textContent = mode === "max" ? "Compressing (max mode)…" : "Compressing…";
  const bufs = await Promise.all(files.map((f) => f.arrayBuffer()));
  if (!accepts(compress, id)) return; // new files were picked while reading
  const msg: ToWorker = {
    type: "compress",
    id,
    files: files.map((f, i) => ({ name: f.name, buf: bufs[i], lastModified: f.lastModified })),
    mode,
  };
  worker.postMessage(msg, bufs);
}

compressBtn.addEventListener("click", async () => {
  if (compress.kind === "done") {
    fileInput.value = "";
    fileInput.click();
    return;
  }
  if (compress.kind !== "ready" && compress.kind !== "failed") return;
  const files = compress.input;
  const mode = selectedMode();
  if (ext && needsTab(mode, totalSize(files), inTab)) {
    // A long job in a popup stops when the popup loses focus: hand the
    // files to a tab and run them there.
    await saveHandoff({ files, mode });
    await ext.tabs.create({ url: ext.runtime.getURL("popup.html?view=tab&job=handoff") });
    window.close();
    return;
  }
  await startCompress(files, mode);
});

function setDownload(a: HTMLAnchorElement, bytes: Uint8Array, type: string, name: string): void {
  const url = URL.createObjectURL(new Blob([bytes as Uint8Array<ArrayBuffer>], { type }));
  downloadUrls.push(url);
  a.href = url;
  a.download = name;
  a.setAttribute("aria-disabled", "false");
}

function showCompressed(msg: Extract<FromWorker, { type: "done" }>, files: File[], mode: GzMode): void {
  const zip = new Uint8Array(msg.zip.buf);
  const size = totalSize(files);
  $("gz-mode").textContent = mode;
  const results: Record<string, { out: Output; size: number }> = { zip: { out: msg.zip, size: zip.length } };
  if (msg.gz && msg.shr) {
    results.gz = { out: msg.gz, size: msg.gz.buf.byteLength };
    results.shr = { out: msg.shr, size: msg.shr.buf.byteLength };
  }
  for (const [key, { out, size: n }] of Object.entries(results)) {
    $(`${key}-size`).textContent = formatBytes(n);
    // A result larger than the original fills the whole bar.
    $(`${key}-bar`).style.width = `${size === 0 ? 100 : Math.min(100, (n / size) * 100)}%`;
    $(`${key}-ratio`).textContent = formatRatio(size, n);
    $(`${key}-time`).textContent = formatMs(out.ms);
    const check = $(`${key}-check`);
    check.textContent = verdict(out.check, true).word;
    check.classList.toggle("bad", !out.check.match);
  }
  // The smallest result in the accent colour.
  const smallest = Math.min(...Object.values(results).map((r) => r.size));
  for (const key of ["gz", "shr", "zip"]) {
    $(`${key}-row`).hidden = !results[key];
    $(`${key}-row`).classList.toggle("win", results[key]?.size === smallest);
  }

  // Every result must decode to the original for a MATCH.
  const checks = Object.values(results).map((r) => r.out.check);
  const failed = checks.find((c) => !c.match);
  showVerdict($("check-verdict"), failed ?? msg.zip.check, true);
  if (!failed) {
    $("check-verdict").querySelector("span")!.textContent =
      files.length === 1 ? "all three results decode to the original" : `all ${files.length} files decode to the originals`;
  }
  showHash(
    $("check-hash"),
    files.length === 1 ? "SHA-256 (original and every result)" : "SHA-256 (all files, joined)",
    failed ? undefined : msg.zip.check.originalSha256,
  );

  const one = msg.gz && msg.shr ? { gz: msg.gz, shr: new Uint8Array(msg.shr.buf) } : undefined;
  $("compare-table").classList.toggle("many", !one);
  $("many-note").hidden = !!one;
  $("hex").hidden = !one;
  $("header-facts").hidden = !one;
  $("file-list").hidden = !!one;
  downloads.gz.hidden = !one;
  downloads.shr.hidden = !one;
  document.querySelector(".actions")!.classList.toggle("four", !!one);
  if (one) {
    showGzip(new Uint8Array(one.gz.buf), files[0], one.gz.crc32);
    setDownload(downloads.gz, new Uint8Array(one.gz.buf), "application/gzip", outputName(files[0].name));
    setDownload(downloads.shr, one.shr, "application/octet-stream", outputName(files[0].name, ".shr"));
  } else {
    fillFacts($("size-facts"), [{ label: "Original", value: formatBytes(size) }]);
    fillFacts($("file-list"), files.map((f) => ({ label: f.name, value: formatBytes(f.size) })));
  }
  setDownload(downloads.zip, zip, "application/zip", files.length === 1 ? outputName(files[0].name, ".zip") : "shrinkr.zip");
  $("result").hidden = false;
  status.textContent = "";
}

// The first bytes and header facts of the .gz (one file only).
function showGzip(gz: Uint8Array, f: File, crc32: number): void {
  const hex = hexBytes(gz);
  const hexEl = $("hex");
  hexEl.replaceChildren();
  hex.forEach((h, i) => {
    const span = document.createElement(i < 3 ? "b" : "span");
    span.textContent = h;
    hexEl.append(span, " ");
  });
  if (gz.length > hex.length) hexEl.append("…");
  fillFacts($("header-facts"), describeGzip(gz));
  fillFacts($("size-facts"), [
    { label: "Original", value: formatBytes(f.size) },
    { label: "CRC-32", value: formatCrc32(crc32) },
  ]);
}

// A tab opened for a long job: take the file the popup handed over.
if (inTab && new URLSearchParams(location.search).get("job") === "handoff") {
  void takeHandoff().then((h) => {
    if (!h) {
      status.textContent = "The file did not arrive from the popup. Pick it again here.";
      return;
    }
    setMode(h.mode);
    pickFiles(h.files);
    void startCompress(h.files, h.mode);
  });
}

// ---- Verify ---------------------------------------------------------------
const verifyBtn = $<HTMLButtonElement>("verify");
const verifyStatus = $<HTMLParagraphElement>("verify-status");
interface VerifyInput {
  packed?: File;
  original?: File;
}
let verifyState: JobState<VerifyInput> = { kind: "empty" };
let verifyInput: VerifyInput = {};

function setVerify(e: JobEvent<VerifyInput>): void {
  verifyState = next(verifyState, e);
  verifyBtn.disabled = view(verifyState, { afterDone: "run", canRun: (i) => !!(i.packed && i.original) }).disabled;
}

function pickedLine(el: HTMLElement, f: File): void {
  const strong = document.createElement("strong");
  strong.textContent = f.name;
  const size = document.createElement("span");
  size.textContent = ` ${formatBytes(f.size)}`;
  el.replaceChildren(strong, size);
}

function verifyInputChanged(change: VerifyInput): void {
  verifyInput = { ...verifyInput, ...change };
  $("verify-result").hidden = true;
  verifyStatus.textContent = "";
  setVerify({ type: "input", input: verifyInput }); // drops a job in flight
}

fileTarget($<HTMLLabelElement>("drop-gz"), $<HTMLInputElement>("file-gz"), (f) => {
  pickedLine($("gz-line"), f);
  verifyInputChanged({ packed: f });
});
fileTarget($<HTMLLabelElement>("drop-original"), $<HTMLInputElement>("file-original"), (f) => {
  pickedLine($("original-line"), f);
  verifyInputChanged({ original: f });
});

verifyBtn.addEventListener("click", async () => {
  if (verifyState.kind === "empty" || verifyState.kind === "running") return;
  const { packed: packedFile, original: originalFile } = verifyState.input;
  if (!packedFile || !originalFile) return;
  const id = ++jobId;
  setVerify({ type: "start", id });
  $("verify-result").hidden = true;
  verifyStatus.textContent = "Decoding and comparing…";
  const [packed, original] = await Promise.all([packedFile.arrayBuffer(), originalFile.arrayBuffer()]);
  if (!accepts(verifyState, id)) return; // an input changed while reading
  const msg: ToWorker = { type: "verify", id, packed, original };
  worker.postMessage(msg, [packed, original]);
});

function showVerified(msg: Extract<FromWorker, { type: "verified" }>): void {
  const r = msg.result;
  showVerdict($("verify-verdict"), r, false);
  fillFacts($("verify-facts"), [
    { label: "Decoded", value: r.error ? "n/a" : formatBytes(r.decodedSize) },
    { label: "Original", value: formatBytes(r.originalSize) },
    { label: "Time", value: formatMs(msg.ms) },
  ]);
  showHash($("verify-hash-decoded"), "Decoded SHA-256", r.decodedSha256);
  showHash($("verify-hash-original"), "Original SHA-256", r.originalSha256);
  $("verify-result").hidden = false;
  verifyStatus.textContent = "";
}

// ---- Worker replies ---------------------------------------------------------
// A reply counts only for the job in flight (job-state.ts); any other id is
// an older job whose input was replaced.
worker.onmessage = (event: MessageEvent<FromWorker>) => {
  const msg = event.data;
  if (accepts(compress, msg.id)) {
    if (msg.type === "error") {
      status.textContent = `Error: ${msg.message}`;
      setCompress({ type: "reply", id: msg.id, ok: false, message: msg.message });
    } else if (msg.type === "done") {
      showCompressed(msg, compress.input, compressMode);
      setCompress({ type: "reply", id: msg.id, ok: true });
    }
  } else if (accepts(verifyState, msg.id)) {
    if (msg.type === "error") {
      verifyStatus.textContent = `Error: ${msg.message}`;
      setVerify({ type: "reply", id: msg.id, ok: false, message: msg.message });
    } else if (msg.type === "verified") {
      showVerified(msg);
      setVerify({ type: "reply", id: msg.id, ok: true });
    }
  }
};
