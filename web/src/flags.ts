// Per-browser feature flags, from web/flags/<browser>.json. scripts/build.ts
// replaces __SHRINKR_FLAGS__ with that file's content in each build.
export interface Flags {
  // Open the page in a full tab instead of using the popup. Safari: a blob
  // download link does nothing in a Safari extension popup (tested
  // 2026-12-02); it works in a tab.
  alwaysTab: boolean;
}

declare const __SHRINKR_FLAGS__: Flags;
export const flags: Flags = __SHRINKR_FLAGS__;
