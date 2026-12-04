// The life of one job on a panel (compress, verify, image), as one explicit
// state instead of loose flags. `I` is the job's input: a File, or the pair
// of files that verify compares.
//
//   empty --input--> ready --start--> running --reply ok--> done
//                      ^                 |    \--reply error--> failed
//                      |                 |
//                      +----input--------+   (a new file drops the job in flight)
//   done | failed --settings--> ready;  done | failed --start--> running
//
// A worker reply counts only while its job is the one running; any other
// reply belongs to a job whose input was replaced, and is ignored.

export type JobState<I> =
  | { kind: "empty" }
  | { kind: "ready"; input: I }
  | { kind: "running"; input: I; id: number }
  | { kind: "done"; input: I }
  | { kind: "failed"; input: I; message: string };

export type JobEvent<I> =
  | { type: "input"; input: I } // a file (or pair) was picked
  | { type: "start"; id: number }
  | { type: "reply"; id: number; ok: true }
  | { type: "reply"; id: number; ok: false; message: string }
  | { type: "settings" }; // a mode or setting changed

export function next<I>(s: JobState<I>, e: JobEvent<I>): JobState<I> {
  switch (e.type) {
    case "input":
      return { kind: "ready", input: e.input };
    case "start":
      return s.kind === "empty" || s.kind === "running" ? s : { kind: "running", input: s.input, id: e.id };
    case "reply":
      if (!accepts(s, e.id)) return s;
      return e.ok ? { kind: "done", input: s.input } : { kind: "failed", input: s.input, message: e.message };
    case "settings":
      return s.kind === "done" || s.kind === "failed" ? { kind: "ready", input: s.input } : s;
  }
}

// True when a reply with this id belongs to the job in flight.
export function accepts<I>(s: JobState<I>, id: number): s is Extract<JobState<I>, { kind: "running" }> {
  return s.kind === "running" && s.id === id;
}

export interface JobView {
  label: "run" | "new file"; // "run" is the panel's own word: compress, verify
  disabled: boolean;
}

export function view<I>(
  s: JobState<I>,
  opts: { afterDone: "run" | "new file"; canRun?: (input: I) => boolean },
): JobView {
  switch (s.kind) {
    case "empty":
      return { label: "run", disabled: true };
    case "ready":
      return { label: "run", disabled: !(opts.canRun?.(s.input) ?? true) };
    case "running":
      return { label: "run", disabled: true };
    case "done":
      return { label: opts.afterDone, disabled: false };
    case "failed":
      return { label: "run", disabled: false };
  }
}
