// The Shrinkr page. Runs in the toolbar popup or, after "open in tab", in a
// full tab. It never compresses or decodes anything itself: the worker does.
import type { FromWorker, ToWorker } from "./messages.ts";
import type { VerifyResult } from "./verify.ts";
import { flags } from "./flags.ts";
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

// Chrome, Edge and Safari expose `chrome`; Firefox and Safari also expose
// `browser`. tabs.create needs no permission.
type ExtensionApi = { runtime: { getURL(path: string): string }; tabs: { create(o: { url: string }): unknown } };
const ext: ExtensionApi | undefined =
  (globalThis as { browser?: ExtensionApi }).browser ?? (globalThis as { chrome?: ExtensionApi }).chrome;

const $ = <T extends HTMLElement>(id: string) => document.getElementById(id) as T;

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
if (flags.alwaysTab && !inTab && ext) void moveToTab();

// ---- Tabs -----------------------------------------------------------------
const tabs = [$<HTMLButtonElement>("tab-compress"), $<HTMLButtonElement>("tab-verify")];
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

// ---- Shared helpers ---------------------------------------------------------
const worker = new Worker(new URL("worker.js", import.meta.url), { type: "module" });
let jobId = 0;

function fillFacts(dl: HTMLElement, facts: { label: string; value: string }[]): void {
  dl.replaceChildren(
    ...facts.flatMap(({ label, value }) => {
      const dt = document.createElement("dt");
      dt.textContent = label;
      const dd = document.createElement("dd");
      dd.textContent = value;
      return [dt, dd];
    }),
  );
}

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

// Accept a file from an <input type=file> or a drop on its label.
function fileTarget(label: HTMLLabelElement, input: HTMLInputElement, onFile: (f: File) => void): void {
  input.addEventListener("change", () => {
    const f = input.files?.[0];
    if (f) onFile(f);
  });
  label.addEventListener("dragover", (e) => {
    e.preventDefault();
    label.classList.add("over");
  });
  label.addEventListener("dragleave", () => label.classList.remove("over"));
  label.addEventListener("drop", (e) => {
    e.preventDefault();
    label.classList.remove("over");
    const f = e.dataTransfer?.files[0];
    if (f) onFile(f);
  });
}

// ---- Compress -------------------------------------------------------------
const fileInput = $<HTMLInputElement>("file");
const compressBtn = $<HTMLButtonElement>("compress");
const download = $<HTMLAnchorElement>("download");
const status = $<HTMLParagraphElement>("status");
let file: File | undefined;
let compressJob = 0;
let downloadUrl: string | undefined;
// After a result, the left button starts a new file instead of compressing
// the same file again.
let showingResult = false;

function setShowingResult(on: boolean): void {
  showingResult = on;
  compressBtn.textContent = on ? "new file" : "compress";
  $("again-hint").hidden = !on;
}

function clearResult(): void {
  $("result").hidden = true;
  status.textContent = "";
  if (downloadUrl) URL.revokeObjectURL(downloadUrl);
  downloadUrl = undefined;
  download.removeAttribute("href");
  download.setAttribute("aria-disabled", "true");
}

fileTarget($<HTMLLabelElement>("drop"), fileInput, (f) => {
  file = f;
  $("drop-hint").hidden = true;
  $("file-line").hidden = false;
  $("file-name").textContent = f.name;
  $("file-size").textContent = formatBytes(f.size);
  compressBtn.disabled = false;
  clearResult();
  setShowingResult(false);
});

compressBtn.addEventListener("click", async () => {
  if (showingResult) {
    fileInput.value = "";
    fileInput.click();
    return;
  }
  if (!file) return;
  clearResult();
  compressBtn.disabled = true;
  status.textContent = "Compressing…";
  const buf = await file.arrayBuffer();
  compressJob = ++jobId;
  const msg: ToWorker = { type: "gzip", id: compressJob, buf };
  worker.postMessage(msg, [buf]);
});

function showCompressed(msg: Extract<FromWorker, { type: "done" }>, f: File): void {
  const out = new Uint8Array(msg.buf);
  const hex = hexBytes(out);
  const hexEl = $("hex");
  hexEl.replaceChildren();
  hex.forEach((h, i) => {
    const span = document.createElement(i < 3 ? "b" : "span");
    span.textContent = h;
    hexEl.append(span, " ");
  });
  if (out.length > hex.length) hexEl.append("…");
  fillFacts($("header-facts"), describeGzip(out));
  fillFacts($("size-facts"), [
    { label: "Original", value: formatBytes(f.size) },
    { label: "Compressed", value: formatBytes(out.length) },
    { label: "Ratio", value: formatRatio(f.size, out.length) },
    { label: "CRC-32", value: formatCrc32(msg.crc32) },
    { label: "Time", value: formatMs(msg.ms) },
  ]);
  showVerdict($("check-verdict"), msg.check, true);
  showHash($("check-hash"), "SHA-256 (both)", msg.check.match ? msg.check.originalSha256 : undefined);
  $("result").hidden = false;
  status.textContent = "";

  downloadUrl = URL.createObjectURL(new Blob([out], { type: "application/gzip" }));
  download.href = downloadUrl;
  download.download = outputName(f.name);
  download.setAttribute("aria-disabled", "false");
  setShowingResult(true);
}

// ---- Verify ---------------------------------------------------------------
const verifyBtn = $<HTMLButtonElement>("verify");
const verifyStatus = $<HTMLParagraphElement>("verify-status");
let gzFile: File | undefined;
let originalFile: File | undefined;
let verifyJob = 0;

function pickedLine(el: HTMLElement, f: File): void {
  const strong = document.createElement("strong");
  strong.textContent = f.name;
  const size = document.createElement("span");
  size.textContent = ` ${formatBytes(f.size)}`;
  el.replaceChildren(strong, size);
}

function verifyInputsChanged(): void {
  $("verify-result").hidden = true;
  verifyStatus.textContent = "";
  verifyBtn.disabled = !(gzFile && originalFile);
}

fileTarget($<HTMLLabelElement>("drop-gz"), $<HTMLInputElement>("file-gz"), (f) => {
  gzFile = f;
  pickedLine($("gz-line"), f);
  verifyInputsChanged();
});
fileTarget($<HTMLLabelElement>("drop-original"), $<HTMLInputElement>("file-original"), (f) => {
  originalFile = f;
  pickedLine($("original-line"), f);
  verifyInputsChanged();
});

verifyBtn.addEventListener("click", async () => {
  if (!gzFile || !originalFile) return;
  verifyBtn.disabled = true;
  $("verify-result").hidden = true;
  verifyStatus.textContent = "Decoding and comparing…";
  const [gz, original] = await Promise.all([gzFile.arrayBuffer(), originalFile.arrayBuffer()]);
  verifyJob = ++jobId;
  const msg: ToWorker = { type: "verify", id: verifyJob, gz, original };
  worker.postMessage(msg, [gz, original]);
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
  verifyBtn.disabled = false;
}

// ---- Worker replies ---------------------------------------------------------
worker.onmessage = (event: MessageEvent<FromWorker>) => {
  const msg = event.data;
  if (msg.id === compressJob && file) {
    compressBtn.disabled = false;
    if (msg.type === "error") status.textContent = `Error: ${msg.message}`;
    else if (msg.type === "done") showCompressed(msg, file);
  } else if (msg.id === verifyJob) {
    if (msg.type === "error") {
      verifyStatus.textContent = `Error: ${msg.message}`;
      verifyBtn.disabled = false;
    } else if (msg.type === "verified") {
      showVerified(msg);
    }
  }
  // Any other id is an older job whose input was replaced: ignore it.
};
