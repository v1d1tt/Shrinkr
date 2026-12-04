import { describe, expect, it } from "vitest";
import { accepts, type JobEvent, type JobState, next, view } from "../src/job-state.ts";

const a = "file-a";
const b = "file-b";
type S = JobState<string>;
type E = JobEvent<string>;

const empty: S = { kind: "empty" };
const ready: S = { kind: "ready", input: a };
const running: S = { kind: "running", input: a, id: 7 };
const done: S = { kind: "done", input: a };
const failed: S = { kind: "failed", input: a, message: "bad" };

// Every state against every event: [from, event, to].
const table: [string, S, E, S][] = [
  ["empty + input", empty, { type: "input", input: a }, ready],
  ["empty + start", empty, { type: "start", id: 1 }, empty],
  ["empty + reply", empty, { type: "reply", id: 1, ok: true }, empty],
  ["empty + settings", empty, { type: "settings" }, empty],

  ["ready + input", ready, { type: "input", input: b }, { kind: "ready", input: b }],
  ["ready + start", ready, { type: "start", id: 7 }, running],
  ["ready + reply", ready, { type: "reply", id: 7, ok: true }, ready],
  ["ready + settings", ready, { type: "settings" }, ready],

  // A new file during a job drops the job: its reply no longer matches.
  ["running + input", running, { type: "input", input: b }, { kind: "ready", input: b }],
  ["running + start", running, { type: "start", id: 8 }, running],
  ["running + reply ok", running, { type: "reply", id: 7, ok: true }, done],
  ["running + reply error", running, { type: "reply", id: 7, ok: false, message: "bad" }, failed],
  ["running + reply of an older job", running, { type: "reply", id: 6, ok: true }, running],
  ["running + settings", running, { type: "settings" }, running],

  ["done + input", done, { type: "input", input: b }, { kind: "ready", input: b }],
  ["done + start", done, { type: "start", id: 9 }, { kind: "running", input: a, id: 9 }],
  ["done + reply", done, { type: "reply", id: 7, ok: true }, done],
  ["done + settings", done, { type: "settings" }, ready],

  ["failed + input", failed, { type: "input", input: b }, { kind: "ready", input: b }],
  ["failed + start", failed, { type: "start", id: 9 }, { kind: "running", input: a, id: 9 }],
  ["failed + reply", failed, { type: "reply", id: 7, ok: true }, failed],
  ["failed + settings", failed, { type: "settings" }, ready],
];

describe("job state machine", () => {
  it.each(table)("%s", (_name, from, event, to) => {
    expect(next(from, event)).toEqual(to);
  });

  it("the bug it fixes: pick B during A's job, then A's reply arrives", () => {
    let s: S = next(next(empty, { type: "input", input: a }), { type: "start", id: 1 });
    s = next(s, { type: "input", input: b });
    expect(accepts(s, 1)).toBe(false); // A's result is not shown under B's name
    s = next(s, { type: "reply", id: 1, ok: true });
    expect(s).toEqual({ kind: "ready", input: b });
  });

  it("accepts only the reply of the job in flight", () => {
    expect(accepts(running, 7)).toBe(true);
    expect(accepts(running, 6)).toBe(false);
    expect(accepts(done, 7)).toBe(false);
  });
});

describe("button view", () => {
  const newFile = { afterDone: "new file" as const };
  it.each([
    ["empty", empty, { label: "run", disabled: true }],
    ["ready", ready, { label: "run", disabled: false }],
    ["running", running, { label: "run", disabled: true }],
    ["done", done, { label: "new file", disabled: false }],
    ["failed (try again)", failed, { label: "run", disabled: false }],
  ] as [string, S, ReturnType<typeof view>][])("%s", (_name, s, v) => {
    expect(view(s, newFile)).toEqual(v);
  });

  it("verify: run again after done; needs both inputs", () => {
    const opts = { afterDone: "run" as const, canRun: (i: string) => i === a };
    expect(view(done, opts)).toEqual({ label: "run", disabled: false });
    expect(view({ kind: "ready", input: b }, opts)).toEqual({ label: "run", disabled: true });
  });
});
