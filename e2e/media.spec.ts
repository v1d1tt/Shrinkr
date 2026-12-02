// The media tab in the real extension. Test media is made at test time
// (our CLI for WAV, FFmpeg for MP4), so nothing large is in git. The outputs
// are checked with the reference tools: flac -t, ffprobe and ffmpeg.
import { execFileSync } from "node:child_process";
import { mkdtempSync, readFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import type { Page } from "@playwright/test";
import { expect, test } from "./fixtures.ts";

const work = mkdtempSync(join(tmpdir(), "shrinkr-media-"));
const cli = join(import.meta.dirname, "../build/shrinkr-cli");

function makeWav(): string {
  const path = join(work, "music.wav");
  execFileSync(cli, ["test-wav", "music", path]);
  return path;
}

function makeMp4(): string {
  const path = join(work, "clip.mp4");
  // moov at the end (FFmpeg's default), H.264 with B-frames, AAC audio.
  execFileSync("ffmpeg", ["-v", "error", "-y", "-f", "lavfi", "-i", "testsrc2=size=320x240:rate=30:duration=4", "-f", "lavfi", "-i", "sine=frequency=440:duration=4",
    "-c:v", "libx264", "-bf", "2", "-g", "30", "-b:v", "1500k", "-c:a", "aac", "-b:a", "96k", path]);
  return path;
}

async function openMedia(page: Page, extensionId: string, inTab = false): Promise<void> {
  await page.goto(`chrome-extension://${extensionId}/popup.html${inTab ? "?view=tab#media" : ""}`);
  if (!inTab) await page.getByRole("tab", { name: "media" }).click();
  await expect(page.locator("#panel-media")).toBeVisible();
}

async function saveDownload(page: Page, name: string): Promise<string> {
  const [download] = await Promise.all([page.waitForEvent("download"), page.locator("#media-download").click()]);
  const path = join(work, name);
  await download.saveAs(path);
  return path;
}

test("WAV to FLAC: our decoder matches, and flac -t accepts the download", async ({ page, extensionId }) => {
  const errors: string[] = [];
  page.on("pageerror", (e) => errors.push(e.message));
  await openMedia(page, extensionId);
  await page.locator("#file-media").setInputFiles(makeWav());
  await expect(page.getByLabel("FLAC, lossless")).toBeChecked();
  await page.locator("#media-run").click();
  await expect(page.locator("#media-verdict b")).toHaveText("MATCH", { timeout: 30_000 });
  await expect(page.locator("#media-facts")).toContainText("M/S");
  const flac = await saveDownload(page, "out.flac");
  expect(readFileSync(flac).subarray(0, 4).toString()).toBe("fLaC");
  execFileSync("flac", ["--test", "--silent", flac]); // throws if flac rejects the file

  // The FLAC check mode: the download against the WAV.
  await page.locator("#file-media").setInputFiles(flac);
  await expect(page.getByLabel("Check against the original WAV")).toBeChecked();
  await page.locator("#file-media-wav").setInputFiles(join(work, "music.wav"));
  await page.getByRole("button", { name: "check" }).click();
  await expect(page.locator("#media-verdict b")).toHaveText("MATCH");
  expect(errors).toEqual([]);
});

test("MP4 fast start: moov moves first and every frame is the same", async ({ page, extensionId }) => {
  const input = makeMp4();
  await openMedia(page, extensionId);
  await page.locator("#file-media").setInputFiles(input);
  await expect(page.locator("#media-info")).toContainText("avc1.");
  await page.locator("#media-run").click();
  await expect(page.locator("#media-verdict b")).toHaveText("READS BACK", { timeout: 30_000 });
  const out = await saveDownload(page, "clip.faststart.mp4");
  const frames = (f: string) => execFileSync("ffmpeg", ["-v", "error", "-i", f, "-f", "framemd5", "-"]).toString().replace(/^#.*\n/gm, "");
  expect(frames(out)).toBe(frames(input));
  // moov comes right after ftyp.
  const head = readFileSync(out).subarray(0, 64);
  expect(head.subarray(4, 8).toString()).toBe("ftyp");
  expect(head.subarray(head.readUInt32BE(0) + 4, head.readUInt32BE(0) + 8).toString()).toBe("moov");
});

test("MP4 re-encode to a target size runs in the tab and fits the target", async ({ page, extensionId }) => {
  await openMedia(page, extensionId);
  // Playwright's Chromium on Linux may ship without H.264 (a licensing
  // choice of the build); the test then reports a skip with this reason.
  const canTranscode = await page.evaluate(async () =>
    typeof VideoEncoder !== "undefined" &&
    (await VideoEncoder.isConfigSupported({ codec: "avc1.42e01f", width: 320, height: 240, bitrate: 500_000 })).supported === true &&
    (await VideoDecoder.isConfigSupported({ codec: "avc1.64000d", codedWidth: 320, codedHeight: 240 })).supported === true,
  );
  test.skip(!canTranscode, "this Chromium build cannot decode and encode H.264");

  const input = makeMp4();
  // In the popup, the video job hands the file to a full tab and runs there.
  await page.locator("#file-media").setInputFiles(input);
  await page.getByLabel("Re-encode H.264 to a size").check();
  await expect(page.locator("#media-tab-note")).toBeVisible();
  const target = 300_000;
  await page.getByLabel("Target size in MB").fill(String(target / 1e6));
  const [tab] = await Promise.all([page.context().waitForEvent("page"), page.getByRole("button", { name: "run in tab" }).click()]);
  await expect(tab.locator("#media-line")).toContainText("clip.mp4");
  await expect(tab.getByLabel("Re-encode H.264 to a size")).toBeChecked();
  await expect(tab.locator("#media-verdict b")).toHaveText("READS BACK", { timeout: 60_000 });
  const out = await saveDownload(tab, "clip.small.mp4");
  const size = readFileSync(out).length;
  expect(size).toBeLessThanOrEqual(target);
  expect(size).toBeGreaterThan(target * 0.5); // the search uses the budget, not a tiny bitrate
  const err = execFileSync("ffmpeg", ["-v", "error", "-i", out, "-f", "null", "-"], { encoding: "utf8", stdio: ["ignore", "pipe", "pipe"] });
  expect(err).toBe("");
  const probe = JSON.parse(execFileSync("ffprobe", ["-v", "error", "-show_streams", "-of", "json", out]).toString()) as { streams: { codec_name: string; nb_frames: string }[] };
  expect(probe.streams.map((s) => s.codec_name).sort()).toEqual(["aac", "h264"]);
  expect(Number(probe.streams.find((s) => s.codec_name === "h264")!.nb_frames)).toBe(120);
});

test("WAV to M4A with the browser's AAC or Opus encoder", async ({ page, extensionId }) => {
  await openMedia(page, extensionId);
  await page.locator("#file-media").setInputFiles(makeWav());
  await page.getByLabel("M4A, lossy").check();
  await page.getByLabel("Audio bitrate").selectOption(String(96_000));
  await page.locator("#media-run").click();
  await expect(page.locator("#media-verdict b")).toHaveText("READS BACK", { timeout: 30_000 });
  const out = await saveDownload(page, "music.m4a");
  const probe = JSON.parse(execFileSync("ffprobe", ["-v", "error", "-show_streams", "-show_format", "-of", "json", out]).toString()) as {
    streams: { codec_name: string; channels: number }[];
    format: { duration: string };
  };
  expect(["aac", "opus"]).toContain(probe.streams[0].codec_name);
  expect(probe.streams[0].channels).toBe(2);
  expect(Number(probe.format.duration)).toBeCloseTo(3, 0);
  execFileSync("ffmpeg", ["-v", "error", "-i", out, "-f", "null", "-"]);
});
