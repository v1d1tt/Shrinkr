// Per-browser feature flags, from web/flags/<browser>.json. scripts/build.ts
// replaces __SHRINKR_FLAGS__ with that file's content in each build.
export interface Flags {
  // The build has no popup: the toolbar icon opens the page in a full tab
  // (web/src/background.ts; the manifest change file drops default_popup).
  // Safari: a blob download link does nothing in a Safari extension popup
  // (tested 2026-12-02); it works in a tab.
  alwaysTab: boolean;
}

declare const __SHRINKR_FLAGS__: Flags;
export const flags: Flags = __SHRINKR_FLAGS__;
