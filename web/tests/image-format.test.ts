import { describe, expect, it } from "vitest";
import {
  describeStorage,
  formatPsnr,
  imageFacts,
  imageOutputName,
  imageVerdict,
  sliderSpec,
  targetFrom,
} from "../src/image-format.ts";
import type { ImageOutcome } from "../src/image-job.ts";

const base: ImageOutcome = {
  kind: "png",
  bytes: new Uint8Array(500),
  ext: ".png",
  width: 40,
  height: 30,
  inputFormat: "PNG",
  png: { colorType: 3, bitDepth: 4, palette: 12, strategy: 7, key: false },
  same: 2,
  checkedBy: "our PNG reader",
};

describe("image tab text", () => {
  it("describes how the PNG stores the pixels", () => {
    expect(describeStorage({ colorType: 3, bitDepth: 4, palette: 12, strategy: 0, key: false })).toBe("palette of 12, 4 bits");
    expect(describeStorage({ colorType: 0, bitDepth: 1, palette: 0, strategy: 0, key: false })).toBe("gray, 1 bit");
    expect(describeStorage({ colorType: 2, bitDepth: 8, palette: 0, strategy: 0, key: true })).toBe("RGB + key colour, 8 bits");
  });

  it("lists the facts as labelled lines, with no middle dots", () => {
    const facts = imageFacts(base, 1000, 12.4);
    expect(facts.map((f) => f.label)).toEqual(["Original", "PNG", "Ratio", "Stored as", "Row filters", "Pixels", "Time"]);
    expect(facts.find((f) => f.label === "Row filters")?.value).toBe("brute force");
    expect(facts.find((f) => f.label === "Ratio")?.value).toBe("50.00 %");
    for (const f of facts) expect(f.value).not.toContain("·");
  });

  it("shows the target line for JPEG", () => {
    const o: ImageOutcome = { ...base, kind: "jpeg", ext: ".jpg", png: undefined, same: undefined,
      jpeg: { quality: 83.44, reached: true, encodes: 9 }, ssim: 0.9812, psnr: 38.123, checkedBy: "the browser" };
    const facts = imageFacts(o, 10000, 1840, { by: "size", bytes: 200000 });
    expect(facts.find((f) => f.label === "Target")?.value).toBe("at most 200,000 B, reached");
    expect(facts.find((f) => f.label === "Quality used")?.value).toBe("83.4");
    expect(facts.find((f) => f.label === "PSNR")?.value).toBe("38.12 dB");
    expect(imageVerdict(o)).toEqual({ word: "0.9812", detail: "SSIM against the original, decoded by the browser", bad: false });
  });

  it("verdicts for lossless results", () => {
    expect(imageVerdict(base).word).toBe("MATCH");
    expect(imageVerdict({ ...base, same: 1 }).detail).toContain("hidden colour");
    expect(imageVerdict({ ...base, same: 0 })).toMatchObject({ word: "NO MATCH", bad: true });
    expect(formatPsnr(Infinity)).toBe("exact");
  });

  it("slider ranges and targets", () => {
    const size = sliderSpec("size", 1_204_331);
    expect([size.min, size.max, size.value]).toEqual([1, 1205, 301]);
    expect(size.text(200)).toBe("200 kB");
    expect(targetFrom("size", 200)).toEqual({ by: "size", bytes: 200000 });
    expect(sliderSpec("ssim", 0).text(0.98)).toBe("0.980");
    expect(sliderSpec("colors", 0).value).toBe(256);
  });

  it("names the download", () => {
    expect(imageOutputName("photo.png", ".jpg")).toBe("photo.shrinkr.jpg");
    expect(imageOutputName("noext", ".png")).toBe("noext.shrinkr.png");
  });
});
