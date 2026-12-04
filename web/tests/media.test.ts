import { describe, expect, it } from "vitest";
import { sniffMedia } from "../src/media/sniff.ts";
import { containerOverhead, searchBitrate, targetFact } from "../src/media/target.ts";

const bytes = (s: string) => new Uint8Array([...s].map((c) => c.charCodeAt(0)));

describe("sniffMedia", () => {
  it("reads the type from the first bytes", () => {
    expect(sniffMedia(bytes("RIFF\0\0\0\0WAVEfmt "))).toBe("wav");
    expect(sniffMedia(bytes("fLaC\0\0\0\x22"))).toBe("flac");
    expect(sniffMedia(bytes("\0\0\0\x20ftypisom\0\0\x02\0"))).toBe("mp4-video");
    expect(sniffMedia(bytes("\0\0\0\x20ftypM4A \0\0\0\0"))).toBe("mp4-audio");
    expect(sniffMedia(bytes("RIFF\0\0\0\0AVI LIST"))).toBe("other");
    expect(sniffMedia(bytes("\x1f\x8b\x08"))).toBe("other");
    expect(sniffMedia(new Uint8Array())).toBe("other");
  });
});

describe("searchBitrate", () => {
  // A fake encoder that overshoots by 10 % plus a fixed 2 KB/s.
  const fake = (calls: number[]) => async (bitrate: number) => {
    calls.push(bitrate);
    return (bitrate / 8) * 1.1 + 2000;
  };

  it("finds the highest bitrate whose predicted size fits the budget", async () => {
    const calls: number[] = [];
    const duration = 60;
    const budget = 10_000_000; // 10 MB
    const r = await searchBitrate(fake(calls), budget, duration, { steps: 12 });
    expect(r.predictedBytes).toBeLessThanOrEqual(budget);
    // The exact answer: (budget / duration - 2000) / 1.1 * 8
    const exact = ((budget / duration - 2000) / 1.1) * 8;
    expect(r.bitrate).toBeLessThanOrEqual(exact);
    expect(r.bitrate).toBeGreaterThan(exact * 0.99);
    expect(calls.length).toBe(13); // one probe at the minimum, then 12 steps
  });

  it("stops at the minimum when even that does not fit", async () => {
    const r = await searchBitrate(fake([]), 1000, 60);
    expect(r.bitrate).toBe(50_000);
    expect(r.predictedBytes).toBeGreaterThan(1000);
  });

  it("rejects an empty budget", async () => {
    await expect(searchBitrate(fake([]), 0, 60)).rejects.toThrow("too small");
  });

  it("leaves room for the container tables", () => {
    expect(containerOverhead(0)).toBe(4096);
    expect(containerOverhead(1000)).toBe(24_096);
  });
});

describe("decodeTimes (B-frame reordering)", async () => {
  const { decodeTimes } = await import("../src/media/video.ts");

  it("keeps times as they are when there is no reordering", () => {
    expect(decodeTimes([0, 512, 1024])).toEqual({ dts: [0, 512, 1024], pts: [0, 512, 1024], edit: -1 });
  });

  it("moves decode times back by the reorder delay and adds an edit list", () => {
    // Decode order I P B B; presentation order I B B P.
    const pts = [0, 1536, 512, 1024, 2048, 3584, 2560, 3072];
    const t = decodeTimes(pts);
    for (let i = 0; i < pts.length; i++) expect(t.dts[i]).toBeLessThanOrEqual(t.pts[i]);
    for (let i = 1; i < pts.length; i++) expect(t.dts[i]).toBeGreaterThan(t.dts[i - 1]);
    expect(t.dts[0]).toBe(0);
    // The smallest delay that keeps dts <= pts is one frame (512): the P
    // frame decoded second is shown fourth.
    expect(t.edit).toBe(512);
    expect(Math.min(...t.pts)).toBe(t.edit);
  });

  it("starts at 0 when the source did not", () => {
    expect(decodeTimes([1000, 2000]).dts).toEqual([0, 1000]);
  });
});

describe("dopsToOpusHead", async () => {
  const { dopsToOpusHead } = await import("../src/media/audio.ts");

  it("turns the big-endian dOps body into a little-endian OpusHead", () => {
    // version 0, 2 channels, pre-skip 312, 48 000 Hz, gain 0, family 0
    const dops = new Uint8Array([0, 2, 0x01, 0x38, 0x00, 0x00, 0xbb, 0x80, 0, 0, 0]);
    const head = dopsToOpusHead(dops);
    expect(new TextDecoder().decode(head.subarray(0, 8))).toBe("OpusHead");
    expect([...head.subarray(8)]).toEqual([1, 2, 0x38, 0x01, 0x80, 0xbb, 0x00, 0x00, 0, 0, 0]);
  });
});

describe("targetFact", () => {
  it("says when the output fits the target", () => {
    expect(targetFact(600_000, 590_000)).toBe("600,000 B, reached");
    expect(targetFact(600_000, 600_000)).toBe("600,000 B, reached");
  });
  // A 60 fps phone clip at 50 kbit/s (the lowest bitrate) was 777,697 B for
  // a 600,000 B target, and the page listed the target with no note.
  it("says when the output is larger than the target", () => {
    expect(targetFact(600_000, 777_697)).toBe("600,000 B, not reached (output is 777,697 B)");
  });
});
