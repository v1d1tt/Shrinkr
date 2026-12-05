// The codec check reads the AAC config out of Safari's ES_Descriptor.
import { describe, expect, it } from "vitest";
import { aacConfigFromDescription } from "../src/codec-probe-run.ts";

// Safari 27's description for AAC-LC 44.1 kHz stereo (same bytes as core/tests/mp4_test.cpp).
const safari = new Uint8Array([0x03, 0x80, 0x80, 0x80, 0x22, 0x00, 0x00, 0x00, 0x04, 0x80, 0x80, 0x80, 0x14, 0x40, 0x14, 0x00, 0x18, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0x80, 0x80, 0x80, 0x02, 0x12, 0x10, 0x06, 0x80, 0x80, 0x80, 0x01, 0x02]);

describe("aacConfigFromDescription", () => {
  it("takes the config out of an ES_Descriptor, with or without esds flags", () => {
    expect([...aacConfigFromDescription(safari)]).toEqual([0x12, 0x10]);
    expect([...aacConfigFromDescription(new Uint8Array([0, 0, 0, 0, ...safari]))]).toEqual([0x12, 0x10]);
  });
  it("keeps a plain config and gives nothing for a cut descriptor", () => {
    expect([...aacConfigFromDescription(new Uint8Array([0x12, 0x10]))]).toEqual([0x12, 0x10]);
    expect(aacConfigFromDescription(safari.subarray(0, 12)).length).toBe(0);
  });
});
