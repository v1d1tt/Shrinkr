// The Shrinkr page. Runs in the toolbar popup or, after "open in tab", in a
// full tab. It never compresses anything itself: the worker does.
import type { FromWorker, ToWorker } from "./messages.ts";
import { flags } from "./flags.ts";
import { describeGzip, formatBytes, formatCrc32, formatMs, formatRatio, hexBytes, outputName } from "./format.ts";

// Chrome, Edge and Safari expose `chrome`; Firefox and Safari also expose
// `browser`. tabs.create needs no permission.
type ExtensionApi = { runtime: { getURL(path: string): string }; tabs: { create(o: { url: string }): unknown } };
const ext: ExtensionApi | undefined =
  (globalThis as { browser?: ExtensionApi }).browser ?? (globalThis as { chrome?: ExtensionApi }).chrome;

const $ = <T extends HTMLElement>(id: string) => document.getElementById(id) as T;
const fileInput = $<HTMLInputElement>("file");
const drop = $<HTMLLabelElement>("drop");
const compressBtn = $<HTMLButtonElement>("compress");
const download = $<HTMLAnchorElement>("download");
const status = $<HTMLParagraphElement>("status");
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

const worker = new Worker(new URL("worker.js", import.meta.url), { type: "module" });
let file: File | undefined;
let jobId = 0;
let downloadUrl: string | undefined;
// After a result, the left button starts a new file instead of compressing
// the same file again.
let showingResult = false;

function setShowingResult(on: boolean): void {
  showingResult = on;
  compressBtn.textContent = on ? "new file" : "compress";
  $("again-hint").hidden = !on;
}

function setFile(f: File): void {
  file = f;
  $("drop-hint").hidden = true;
  $("file-line").hidden = false;
  $("file-name").textContent = f.name;
  $("file-size").textContent = formatBytes(f.size);
  compressBtn.disabled = false;
  clearResult();
  setShowingResult(false);
}

function clearResult(): void {
  $("result").hidden = true;
  status.textContent = "";
  if (downloadUrl) URL.revokeObjectURL(downloadUrl);
  downloadUrl = undefined;
  download.removeAttribute("href");
  download.setAttribute("aria-disabled", "true");
}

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

fileInput.addEventListener("change", () => {
  const f = fileInput.files?.[0];
  if (f) setFile(f);
});
drop.addEventListener("dragover", (e) => {
  e.preventDefault();
  drop.classList.add("over");
});
drop.addEventListener("dragleave", () => drop.classList.remove("over"));
drop.addEventListener("drop", (e) => {
  e.preventDefault();
  drop.classList.remove("over");
  const f = e.dataTransfer?.files[0];
  if (f) setFile(f);
});

compressBtn.addEventListener("click", async () => {
  if (showingResult) {
    fileInput.value = "";
    fileInput.click();
    return;
  }
  if (!file) return;
  const current = file;
  clearResult();
  compressBtn.disabled = true;
  status.textContent = "Compressing…";
  const buf = await current.arrayBuffer();
  const msg: ToWorker = { type: "gzip", id: ++jobId, buf };
  worker.postMessage(msg, [buf]);
});

worker.onmessage = (event: MessageEvent<FromWorker>) => {
  const msg = event.data;
  if (msg.id !== jobId || !file) return; // an older job; a newer file was picked
  compressBtn.disabled = false;
  if (msg.type === "error") {
    status.textContent = `Error: ${msg.message}`;
    return;
  }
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
    { label: "Original", value: formatBytes(file.size) },
    { label: "Compressed", value: formatBytes(out.length) },
    { label: "Ratio", value: formatRatio(file.size, out.length) },
    { label: "CRC-32", value: formatCrc32(msg.crc32) },
    { label: "Time", value: formatMs(msg.ms) },
  ]);
  $("result").hidden = false;
  status.textContent = "Done. This version stores the data without compressing it yet, so the file is a little larger.";

  downloadUrl = URL.createObjectURL(new Blob([out], { type: "application/gzip" }));
  download.href = downloadUrl;
  download.download = outputName(file.name);
  download.setAttribute("aria-disabled", "false");
  setShowingResult(true);
};
