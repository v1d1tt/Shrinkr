// Which jobs leave the popup for a full tab (PRD decision D7). A popup
// closes when it loses focus, and that stops the job, so a job that can
// take more than a few seconds starts in a tab instead.

export type GzMode = "fast" | "max";

// Max mode runs at about 2-6 MB/s in WebAssembly (measured on the
// Canterbury Corpus in Node), and the .shr result and both checks come on
// top. Above 2 MiB a max-mode job can take several seconds.
export const MAX_MODE_POPUP_LIMIT = 2 * 1024 * 1024;

export function needsTab(mode: GzMode, size: number, inTab: boolean): boolean {
  return !inTab && mode === "max" && size > MAX_MODE_POPUP_LIMIT;
}
