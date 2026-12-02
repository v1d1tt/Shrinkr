import { describe, expect, it } from "vitest";
import { describeGzip, formatBytes, formatCrc32, formatMs, formatRatio, hexBytes, outputName } from "../src/format.ts";

describe("format helpers", () => {
  it("formats bytes with thousands separators", () => {
    expect(formatBytes(0)).toBe("0 B");
    expect(formatBytes(49357)).toBe("49,357 B");
  });

  it("gives the ratio as a percent of the original", () => {
    expect(formatRatio(200, 50)).toBe("25.00 %");
    expect(formatRatio(49357, 49380)).toBe("100.05 %");
    expect(formatRatio(0, 23)).toBe("n/a");
  });

  it("prints CRC-32 as 8 hex digits, also for values with the top bit set", () => {
    expect(formatCrc32(0xcbf43926)).toBe("cbf43926");
    expect(formatCrc32(0x1a)).toBe("0000001a");
    expect(formatCrc32(-1)).toBe("ffffffff");
  });

  it("formats time", () => {
    expect(formatMs(0.2)).toBe("under 1 ms");
    expect(formatMs(4.4)).toBe("4 ms");
  });

  it("shows at most 16 bytes as hex", () => {
    expect(hexBytes(new Uint8Array([0x1f, 0x8b, 0x08]))).toEqual(["1f", "8b", "08"]);
    expect(hexBytes(new Uint8Array(40))).toHaveLength(16);
  });

  it("names the output file", () => {
    expect(outputName("notes.txt")).toBe("notes.txt.gz");
    expect(outputName("notes.txt", ".shr")).toBe("notes.txt.shr");
  });
});

describe("describeGzip", () => {
  const header = [0x1f, 0x8b, 0x08, 0, 0, 0, 0, 0, 0, 0xff];

  it("explains a stored block", () => {
    expect(describeGzip(new Uint8Array([...header, 0x01, 0, 0, 0xff, 0xff]))).toEqual([
      { label: "Magic", value: "1f 8b (gzip)" },
      { label: "Method", value: "08 (DEFLATE)" },
      { label: "First block", value: "stored (no compression)" },
    ]);
  });

  it("reads the block type from bits 1-2", () => {
    expect(describeGzip(new Uint8Array([...header, 0b101]))[2].value).toBe("dynamic Huffman");
    expect(describeGzip(new Uint8Array([...header, 0b011]))[2].value).toBe("fixed Huffman");
  });

  it("rejects bytes that are not gzip", () => {
    expect(describeGzip(new Uint8Array([0x50, 0x4b, 3, 4, 0, 0, 0, 0, 0, 0, 0]))).toEqual([
      { label: "Format", value: "not a gzip file" },
    ]);
  });
});

import { verdict } from "../src/format.ts";

describe("verdict", () => {
  it("names a match, a difference and a decode error", () => {
    expect(verdict({ match: true })).toEqual({ word: "MATCH", detail: "the bytes are identical" });
    expect(verdict({ match: true }, true).detail).toBe("decoded result equals the original");
    expect(verdict({ match: false })).toEqual({ word: "NO MATCH", detail: "the decoded bytes differ from the original" });
    expect(verdict({ match: false, error: "CRC-32 does not match" }).detail).toBe("cannot decode: CRC-32 does not match");
  });
});
