import { describe, expect, it } from "vitest";
import { MAX_MODE_POPUP_LIMIT, needsTab } from "../src/jobs.ts";

describe("which jobs move to a tab (D7)", () => {
  it("moves max mode on a large file out of the popup", () => {
    expect(needsTab("max", MAX_MODE_POPUP_LIMIT + 1, false)).toBe(true);
  });
  it("keeps small max-mode jobs and every fast-mode job in the popup", () => {
    expect(needsTab("max", MAX_MODE_POPUP_LIMIT, false)).toBe(false);
    expect(needsTab("fast", 500 * 1024 * 1024, false)).toBe(false);
  });
  it("never moves a job that already runs in a tab", () => {
    expect(needsTab("max", MAX_MODE_POPUP_LIMIT * 10, true)).toBe(false);
  });
});
