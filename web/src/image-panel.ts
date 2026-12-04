// The image tab: pick an image, choose PNG, PNG lossy or JPEG, run the job
// in the image worker, show the result as labelled lines. Layout: the
// owner's choice "A. Plain baseline", with a slider for the setting.
import { formatBytes } from "./format.ts";
import { saveImageHandoff, takeImageHandoff } from "./handoff.ts";
import type { ImageTarget } from "./image.ts";
import { imageFacts, imageOutputName, imageVerdict, KIND_NAMES, sliderSpec, targetFrom } from "./image-format.ts";
import { type ImageJob, type ImageKind, imageNeedsTab } from "./image-job.ts";
import type { FromImageWorker, ToImageWorker } from "./image-messages.ts";
import { accepts, type JobEvent, type JobState, next, view } from "./job-state.ts";

type ExtensionApi = { runtime: { getURL(path: string): string }; tabs: { create(o: { url: string }): unknown } };

export function initImagePanel({ inTab, ext }: { inTab: boolean; ext: ExtensionApi | undefined }): void {
  const $ = <T extends HTMLElement>(id: string) => document.getElementById(id) as T;
  const input = $<HTMLInputElement>("file-image");
  const drop = $<HTMLLabelElement>("drop-image");
  const runBtn = $<HTMLButtonElement>("image-run");
  const download = $<HTMLAnchorElement>("image-download");
  const status = $<HTMLParagraphElement>("image-status");
  const targetSel = $<HTMLSelectElement>("image-target");
  const slider = $<HTMLInputElement>("image-slider");
  const sliderValue = $<HTMLOutputElement>("image-value");
  const dither = $<HTMLInputElement>("image-dither");

  let worker: Worker | undefined; // started on first use: the popup opens fast
  // The image job's state (job-state.ts).
  let state: JobState<File> = { kind: "empty" };
  let jobId = 0;
  let downloadUrl: string | undefined;
  let lastTarget: ImageTarget | undefined;

  const kind = (): ImageKind =>
    (document.querySelector<HTMLInputElement>('input[name="image-kind"]:checked')?.value ?? "png") as ImageKind;

  // ---- Settings ----------------------------------------------------------------
  function setSlider(setting: "colors" | ImageTarget["by"]): void {
    const spec = sliderSpec(setting, state.kind === "empty" ? 1_000_000 : state.input.size);
    $("image-slider-label").textContent = spec.label;
    slider.min = String(spec.min);
    slider.max = String(spec.max);
    slider.step = String(spec.step);
    slider.value = String(spec.value);
    sliderValue.textContent = spec.text(spec.value);
    slider.oninput = () => (sliderValue.textContent = spec.text(Number(slider.value)));
  }

  function showSettings(): void {
    const k = kind();
    $("row-lossless").hidden = k !== "png";
    $("row-target").hidden = k !== "jpeg";
    $("row-slider").hidden = k === "png";
    $("row-dither").hidden = k !== "png-lossy";
    if (k === "png-lossy") setSlider("colors");
    if (k === "jpeg") setSlider(targetSel.value as ImageTarget["by"]);
    download.textContent = k === "jpeg" ? "↓ .jpg" : "↓ .png";
  }

  function currentJob(): ImageJob {
    const k = kind();
    if (k === "png") return { kind: "png" };
    if (k === "png-lossy") return { kind: "png-lossy", colors: Number(slider.value), dither: dither.checked };
    return { kind: "jpeg", target: targetFrom(targetSel.value as ImageTarget["by"], Number(slider.value)) };
  }

  function applyJob(job: ImageJob): void {
    document.querySelector<HTMLInputElement>(`input[name="image-kind"][value="${job.kind}"]`)!.checked = true;
    if (job.kind === "jpeg") targetSel.value = job.target.by;
    showSettings();
    if (job.kind === "png-lossy") {
      slider.value = String(job.colors);
      dither.checked = job.dither;
    } else if (job.kind === "jpeg") {
      slider.value = String(job.target.by === "size" ? job.target.bytes / 1000 : job.target.value);
    }
    slider.dispatchEvent(new Event("input"));
  }

  const settingChanged = () => {
    if (state.kind === "done" || state.kind === "failed") clearResult();
    setState({ type: "settings" });
  };
  document.querySelectorAll<HTMLInputElement>('input[name="image-kind"]').forEach((r) =>
    r.addEventListener("change", () => {
      showSettings();
      settingChanged();
    }),
  );
  targetSel.addEventListener("change", () => {
    setSlider(targetSel.value as ImageTarget["by"]);
    settingChanged();
  });
  slider.addEventListener("change", settingChanged);
  dither.addEventListener("change", settingChanged);

  // ---- File ------------------------------------------------------------------------
  function setState(e: JobEvent<File>): void {
    state = next(state, e);
    const v = view(state, { afterDone: "new file" });
    runBtn.textContent = v.label === "new file" ? "new file" : "compress";
    runBtn.disabled = v.disabled;
    $("image-again").hidden = state.kind !== "done";
  }

  function clearResult(): void {
    $("image-result").hidden = true;
    status.textContent = "";
    if (downloadUrl) URL.revokeObjectURL(downloadUrl);
    downloadUrl = undefined;
    download.removeAttribute("href");
    download.setAttribute("aria-disabled", "true");
  }

  function pick(f: File): void {
    $("image-hint").hidden = true;
    $("image-line").hidden = false;
    $("image-name").textContent = f.name;
    $("image-size").textContent = formatBytes(f.size);
    clearResult();
    setState({ type: "input", input: f }); // drops a job in flight
    showSettings(); // the size slider depends on the file
  }

  input.addEventListener("change", () => input.files?.[0] && pick(input.files[0]));
  drop.addEventListener("dragover", (e) => {
    e.preventDefault();
    drop.classList.add("over");
  });
  drop.addEventListener("dragleave", () => drop.classList.remove("over"));
  drop.addEventListener("drop", (e) => {
    e.preventDefault();
    drop.classList.remove("over");
    const f = e.dataTransfer?.files[0];
    if (f) pick(f);
  });

  // ---- Run -----------------------------------------------------------------------
  async function start(f: File, job: ImageJob): Promise<void> {
    clearResult();
    const id = ++jobId;
    setState({ type: "start", id });
    status.textContent = `Making ${KIND_NAMES[job.kind]}…`;
    lastTarget = job.kind === "jpeg" ? job.target : undefined;
    const buf = await f.arrayBuffer();
    if (!accepts(state, id)) return; // a new file was picked while reading
    worker ??= new Worker(new URL("image-worker.js", import.meta.url), { type: "module" });
    worker.onmessage = onReply;
    const msg: ToImageWorker = { type: "image", id, buf, job };
    worker.postMessage(msg, [buf]);
  }

  runBtn.addEventListener("click", async () => {
    if (state.kind === "done") {
      input.value = "";
      input.click();
      return;
    }
    if (state.kind !== "ready" && state.kind !== "failed") return;
    const file = state.input;
    const job = currentJob();
    if (ext && imageNeedsTab(job, file.size, inTab)) {
      // A long job in a popup stops when the popup loses focus.
      await saveImageHandoff({ file, job });
      await ext.tabs.create({ url: ext.runtime.getURL("popup.html?view=tab&job=image-handoff#image") });
      window.close();
      return;
    }
    await start(file, job);
  });

  function onReply(event: MessageEvent<FromImageWorker>): void {
    const msg = event.data;
    if (!accepts(state, msg.id)) return; // an older job whose file was replaced
    const file = state.input;
    if (msg.type === "error") {
      status.textContent = `Error: ${msg.message}`;
      setState({ type: "reply", id: msg.id, ok: false, message: msg.message });
      return;
    }
    const o = msg.outcome;
    const v = imageVerdict(o);
    const verdict = $("image-verdict");
    verdict.querySelector("b")!.textContent = v.word;
    verdict.querySelector("span")!.textContent = v.detail;
    verdict.classList.toggle("bad", v.bad);
    $("image-facts").replaceChildren(
      ...imageFacts(o, file.size, msg.ms, lastTarget).flatMap(({ label, value }) => {
        const dt = document.createElement("dt");
        dt.textContent = label;
        const dd = document.createElement("dd");
        dd.textContent = value;
        return [dt, dd];
      }),
    );
    $("image-result").hidden = false;
    status.textContent = "";
    const type = o.ext === ".jpg" ? "image/jpeg" : "image/png";
    downloadUrl = URL.createObjectURL(new Blob([o.bytes as Uint8Array<ArrayBuffer>], { type }));
    download.href = downloadUrl;
    download.download = imageOutputName(file.name, o.ext);
    download.setAttribute("aria-disabled", "false");
    setState({ type: "reply", id: msg.id, ok: true });
  }

  showSettings();

  // A tab opened for a long image job: take the file the popup handed over.
  if (inTab && new URLSearchParams(location.search).get("job") === "image-handoff") {
    void takeImageHandoff().then((h) => {
      if (!h) {
        status.textContent = "The image did not arrive from the popup. Pick it again here.";
        return;
      }
      pick(h.file);
      applyJob(h.job);
      void start(h.file, h.job);
    });
  }
}
