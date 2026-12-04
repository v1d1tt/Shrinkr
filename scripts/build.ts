// Build the extension for every browser:
//   web/src (TypeScript) --esbuild--> popup.js, worker.js, image-worker.js (with web/flags/<browser>.json)
//   build-wasm/shrinkr.{mjs,wasm} (run `npm run wasm:build` first)
//   web/manifests/base.json + <browser>.json -> manifest.json
// Output: dist/chrome, dist/edge, dist/firefox, dist/safari.
import { build } from "esbuild";
import { cpSync, existsSync, mkdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { BROWSERS, mergeManifest } from "./manifest.ts";
import { ICON_SIZES, iconPng } from "./icons.ts";

const root = join(import.meta.dirname, "..");
const src = join(root, "web/src");
const stage = join(root, "dist/.stage");

const wasmFiles = ["shrinkr.mjs", "shrinkr.wasm"].map((f) => join(root, "build-wasm", f));
for (const f of wasmFiles) {
  if (!existsSync(f)) throw new Error(`Missing ${f}. Run "npm run wasm:build" first.`);
}

rmSync(join(root, "dist"), { recursive: true, force: true });

// Files shared by all four builds go to a staging folder first.
mkdirSync(stage, { recursive: true });
for (const f of ["popup.html", "popup.css", "codec-probe.html"]) cpSync(join(src, f), join(stage, f));
for (const f of wasmFiles) cpSync(f, join(stage, f.split("/").pop()!));
mkdirSync(join(stage, "icons"));
for (const size of ICON_SIZES) writeFileSync(join(stage, "icons", `icon-${size}.png`), iconPng(size));
mkdirSync(join(stage, "fonts"));
for (const family of ["ibm-plex-sans", "ibm-plex-mono"]) {
  for (const weight of [400, 600]) {
    const name = `${family}-latin-${weight}-normal.woff2`;
    cpSync(join(root, "node_modules/@fontsource", family, "files", name), join(stage, "fonts", name));
  }
  // The SIL Open Font License 1.1 must ship with the fonts.
  cpSync(join(root, "node_modules/@fontsource", family, "LICENSE"), join(stage, "fonts", `${family}-LICENSE.txt`));
}

const base = JSON.parse(readFileSync(join(root, "web/manifests/base.json"), "utf8"));
for (const browser of BROWSERS) {
  const out = join(root, "dist", browser);
  cpSync(stage, out, { recursive: true });
  // The page and worker are bundled once per browser, with that browser's
  // feature flags written into the code.
  const flags = readFileSync(join(root, "web/flags", `${browser}.json`), "utf8");
  await build({
    entryPoints: [join(src, "popup.ts"), join(src, "worker.ts"), join(src, "codec-probe.ts"), join(src, "codec-probe-worker.ts"), join(src, "media-worker.ts"), join(src, "background.ts"), join(src, "image-worker.ts")],
    outdir: out,
    bundle: true,
    format: "esm",
    target: ["chrome120", "firefox128", "safari17"],
    external: ["./shrinkr.mjs"], // loaded at run time, next to worker.js
    define: { __SHRINKR_FLAGS__: JSON.stringify(JSON.parse(flags)) },
    logLevel: "warning",
  });
  const change = JSON.parse(readFileSync(join(root, "web/manifests", `${browser}.json`), "utf8"));
  writeFileSync(join(out, "manifest.json"), JSON.stringify(mergeManifest(base, change), null, 2) + "\n");
}
rmSync(stage, { recursive: true });
console.log(`Built ${BROWSERS.map((b) => `dist/${b}`).join(", ")}`);
