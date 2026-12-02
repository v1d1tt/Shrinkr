// CRC-32 speed in WebAssembly: byte table vs slicing-by-8, built without
// and with wasm SIMD (-msimd128). Run after building both:
//   npm run wasm:build && npm run wasm:build:simd && node scripts/crc-bench.mjs
import { join } from "node:path";

const root = join(import.meta.dirname, "..");
const MB = 64;
const data = new Uint8Array(MB << 20);
let x = 1;
for (let i = 0; i < data.length; i++) {
  x = (Math.imul(x, 1103515245) + 12345) >>> 0;
  data[i] = x >>> 24;
}

for (const [label, dir] of [["no SIMD", "build-wasm"], ["SIMD", "build-wasm-simd"]]) {
  const { default: create } = await import(join(root, dir, "shrinkr.mjs"));
  const mod = await create();
  const ptr = mod._malloc(data.length);
  mod.HEAPU8.set(data, ptr);
  for (const fn of ["_sh_crc32_bytewise", "_sh_crc32"]) {
    let best = Infinity;
    let crc = 0;
    for (let run = 0; run < 5; run++) {
      const t0 = performance.now();
      crc = mod[fn](ptr, data.length) >>> 0;
      best = Math.min(best, performance.now() - t0);
    }
    const name = fn === "_sh_crc32" ? "slicing-by-8" : "byte table";
    console.log(`${label.padEnd(8)} ${name.padEnd(13)} ${crc.toString(16).padStart(8, "0")} ${(MB / (best / 1000)).toFixed(0).padStart(6)} MB/s`);
  }
  mod._free(ptr);
}
