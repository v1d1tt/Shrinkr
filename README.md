# Shrinkr

A private file compressor that runs inside your browser. Your files never leave your computer: there is no server, no account and no network request. The compression code is my own C++, compiled to WebAssembly, and one repo builds the extension for Chrome, Edge, Firefox and Safari.

## Status

Version 2 is a rebuild, in six slices ([PRD](docs/PRD.md)). Slices 1 (walking skeleton) and 2 (DEFLATE and Verify) are done:

- **Compress:** my own DEFLATE encoder writes standard `.gz` files. It finds repeats with hash chains and lazy matching, builds length-limited Huffman codes with package-merge, and picks the smallest of the three block types for each block. Already-compressed data is detected by its byte entropy and stored without a search.
- **Verify:** my own decoder (two-level lookup tables) decodes a `.gz`, and the page compares the result with the original by SHA-256. Every compress is checked this way at once; the verify tab checks any `.gz` against any original, including files made by other tools.
- **Ratio:** on the Canterbury Corpus the output is 0.05 % smaller than `gzip -6` in total (table below). CI fails if it is ever more than 1 % larger.
- **Checks:** the system `gunzip` and zlib open our files; our decoder opens zlib's output at every level; the decoder is fuzzed with libFuzzer, AddressSanitizer and UndefinedBehaviorSanitizer on every PR.
- "Open in tab" moves the page into a full browser tab. Tested by hand in Chrome, Firefox and Safari.

### Canterbury Corpus (fast mode)

| File | Original | `gzip -6` | Shrinkr | Difference |
|---|---:|---:|---:|---:|
| alice29.txt | 152,089 | 54,428 | 54,369 | -0.11 % |
| asyoulik.txt | 125,179 | 48,922 | 48,887 | -0.07 % |
| cp.html | 24,603 | 7,981 | 7,973 | -0.10 % |
| fields.c | 11,150 | 3,143 | 3,133 | -0.32 % |
| grammar.lsp | 3,721 | 1,246 | 1,234 | -0.96 % |
| kennedy.xls | 1,029,744 | 204,016 | 204,079 | +0.03 % |
| lcet10.txt | 426,754 | 144,927 | 144,800 | -0.09 % |
| plrabn12.txt | 481,861 | 195,286 | 195,150 | -0.07 % |
| ptt5 | 513,216 | 56,482 | 56,483 | +0.00 % |
| sum | 38,240 | 13,006 | 13,002 | -0.03 % |
| xargs.1 | 4,227 | 1,756 | 1,748 | -0.46 % |
| **Total** | **2,810,784** | **731,193** | **730,858** | **-0.05 %** |

Measured on macOS with Apple gzip 487 (`scripts/canterbury.sh`); CI runs the same script against GNU gzip on Linux.

### CRC-32 speed (MB/s, 64 MB of random bytes)

| Build | Byte table | Slicing-by-8 |
|---|---:|---:|
| Native (the owner's Mac, clang Release build) | 534 | 2,432 |
| WebAssembly in Node | 499 | 2,133 |
| WebAssembly with SIMD (`-msimd128`) | 499 | 2,127 |

SIMD does not help here (table lookups do not vectorize), so the extension ships the plain WebAssembly build, which runs in every browser. Run with `npm run bench:crc`.

## How it works

```
popup.html / popup.ts      compress tab | verify tab, results, download (blob link)
        | ArrayBuffer (transferred, not copied)
        v
worker.ts                  loads shrinkr.mjs once
        |                  compress: feeds the file in 1 MB parts, then checks the result
        |                  verify: decodes the .gz, SHA-256 of both (Web Crypto)
        v
shrinkr.wasm               C++ core: GzipWriter -> Deflater (LZ77 + Huffman), gunzip -> inflate, CRC-32
```

The extension asks for no permissions. Its content security policy is `script-src 'self' 'wasm-unsafe-eval'`: only its own scripts run, and WebAssembly may compile.

## Build from a fresh clone

You need CMake 3.28 or later, a C++23 compiler, Emscripten 7.0.1 and Node 26.

```bash
git clone https://github.com/v1d1tt/Shrinkr.git && cd Shrinkr
```

```bash
npm ci
```

```bash
npm run core:build && npm run core:test
```

The C++ tests need the zlib headers (`zlib1g-dev` on Ubuntu; included with Xcode on macOS).

```bash
npm run wasm:build
```

```bash
npm run build
```

`npm run build` writes `dist/chrome`, `dist/edge`, `dist/firefox` and `dist/safari`.

## Load the extension

| Browser | Steps |
|---|---|
| Chrome | `chrome://extensions`, turn on Developer mode, Load unpacked, pick `dist/chrome` |
| Edge | `edge://extensions`, turn on Developer mode, Load unpacked, pick `dist/edge` |
| Firefox | `about:debugging#/runtime/this-firefox`, Load Temporary Add-on, pick `dist/firefox/manifest.json` |
| Safari | Settings > Advanced > Show features for web developers; then Settings > Developer > Add Temporary Extension, pick `dist/safari` |

Temporary extensions in Firefox and Safari are removed when the browser quits. Safari asks once for permission to download from the extension.

## Browser differences

Each browser gets the same code. A feature is switched off in one browser only after it was tried there and failed. The switch is a flag in `web/flags/<browser>.json`.

| Browser | Difference | Reason |
|---|---|---|
| Safari | The toolbar icon opens the page in a full tab, not in the popup | In a Safari extension popup the download link does nothing. In a tab it works (tested on 2026-12-02). |

## Tests

| Layer | Tool | Command |
|---|---|---|
| C++ unit tests and round-trip property tests on random inputs | GoogleTest 1.18 | `npm run core:test` |
| Differential: system `gunzip` and zlib open our `.gz`; our decoder opens zlib's output at levels 0-9 and every strategy | CTest + zlib (tests only) | `npm run core:test` |
| The same C++ tests under AddressSanitizer and UndefinedBehaviorSanitizer | clang | CI |
| Fuzzing the decoders, 60 s per PR | libFuzzer + ASan + UBSan | CI |
| Ratio within 1 % of `gzip -6` on the Canterbury Corpus | `scripts/canterbury.sh` | `npm run bench:canterbury` |
| TypeScript, and the real wasm module checked with Node's zlib | Vitest 5.1 | `npm test` |
| End to end: load `dist/chrome`, compress, check, download, gunzip, verify tab | Playwright 1.65 | `npm run e2e` |
| Firefox manifest | web-ext 10.8 | `npm run lint:firefox` |

## Project layout

```
core/            C++23 library (include/, src/, tests/, fuzz/)
cli/             shrinkr-cli, the native command-line tool
wasm/            C interface that the worker calls
web/src/         popup, worker and helpers (TypeScript)
web/manifests/   base manifest + one change file per browser
web/flags/       feature flags per browser
scripts/         build.ts (esbuild + wasm + one manifest per browser), canterbury.sh, crc-bench.mjs
e2e/             Playwright tests
docs/            PRD, ADRs, learning notes
```

## Stack

C++23 with CMake, Emscripten 7.0.1 (native wasm exceptions), TypeScript 7.0, esbuild 0.28, GoogleTest 1.18, zlib (tests only), libFuzzer, Vitest 5.1, Playwright 1.65, web-ext 10.8, GitHub Actions. No compression library ships in the extension: every algorithm in it is in `core/`. The reasons for each choice are in [docs/adr](docs/adr) and [docs/learning](docs/learning).

## Credits

The page uses IBM Plex Sans and IBM Plex Mono (SIL Open Font License 1.1), bundled through Fontsource.

Shrinkr began as a team project for SSE (Society of Software Engineers), DTU. Version 2 is a solo rebuild.
