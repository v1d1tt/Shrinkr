// Merge the base manifest with one browser's change file. Objects merge
// key by key; null removes the key; any other value replaces the base value.
export const BROWSERS = ["chrome", "edge", "firefox", "safari"] as const;
export type Browser = (typeof BROWSERS)[number];

type Json = null | boolean | number | string | Json[] | { [key: string]: Json };

function isObject(v: Json | undefined): v is { [key: string]: Json } {
  return typeof v === "object" && v !== null && !Array.isArray(v);
}

export function mergeManifest(base: Json, change: Json): Json {
  if (!isObject(base) || !isObject(change)) return change;
  const out: { [key: string]: Json } = { ...base };
  for (const [key, value] of Object.entries(change)) {
    if (value === null) delete out[key];
    else out[key] = key in out ? mergeManifest(out[key], value) : value;
  }
  return out;
}
