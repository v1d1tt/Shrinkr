# Shrinkr

A private file compressor that runs inside your browser. Your files never leave your computer: there is no server, no account and no network request. The compression code is my own C++, compiled to WebAssembly, and one repo builds the extension for Chrome, Edge, Firefox and Safari.

## Status

Version 2 is a rebuild, in six slices ([PRD](docs/PRD.md)). Slices 1 (walking skeleton), 2 (DEFLATE and Verify) and 3 (max mode and BWT) are done:

- **Compress, two results side by side:** every file becomes a standard `.gz` and a `.shr` (my own format), and the page shows both with their size, ratio, time and check.
- **`.gz`, fast mode:** hash chains and lazy matching, length-limited Huffman codes from package-merge, and the smallest of the three block types for each block. Already-compressed data is detected by its byte entropy and stored without a search.
- **`.gz`, max mode:** a binary-tree match finder, optimal parsing as a shortest path with 5 cost-model passes, and block splitting. 8.2 % smaller than `gzip -9` on the Canterbury Corpus, within 0.2 % of zopfli, and still a normal `.gz`.
- **`.shr`:** SA-IS suffix array (linear time), Burrows-Wheeler transform, move-to-front, zero-run coding and rANS with up to 16 frequency tables per block; a CRC-32 per block ([format](docs/adr/0004-shr-file-format.md)). Smaller than `bzip2 -9` in total.
- **Verify:** my own decoders read `.gz` and `.shr` (chosen by the first bytes), and the page compares the result with the original by SHA-256. Every compress is checked this way at once; the verify tab checks any file against any original, including `.gz` files made by other tools.
- **Long jobs:** max mode on a file over 2 MiB moves from the popup to a full tab before it starts, because a popup that loses focus stops its job. The file goes with it (IndexedDB, no permission needed).
- **Checks:** the system `gunzip` and zlib open our `.gz` files in both modes; our decoder opens zlib's output at every level; SA-IS is checked against a naive suffix sort; both decoders are fuzzed with libFuzzer, AddressSanitizer and UndefinedBehaviorSanitizer on every PR.
- "Open in tab" moves the page into a full browser tab. Tested by hand in Chrome, Firefox and Safari.

### Benchmark: Canterbury Corpus

CI runs `shrinkr-bench` on every PR and fails if max mode is not smaller than `gzip -9`. Ratio = compressed size / original size, each file on its own; speed on all 11 files joined (2.8 MB), best of 3. Shrinkr runs in the benchmark process; the other tools run as programs, so their time includes a process start.

| Compressor | Total bytes | Ratio | vs `gzip -9` | Compress MB/s | Decompress MB/s |
|---|---:|---:|---:|---:|---:|
| gzip -9 | 730,625 | 25.99 % | +0.00 % | 5.4 | 146.8 |
| zopfli | 669,501 | 23.82 % | -8.37 % | 0.3 | 148.9 |
| Shrinkr fast (.gz) | 730,858 | 26.00 % | +0.03 % | 19.8 | 237.3 |
| Shrinkr max (.gz) | 670,415 | 23.85 % | -8.24 % | 2.1 | 257.5 |
| bzip2 -9 | 542,710 | 19.31 % | -25.72 % | 24.6 | 48.1 |
| Shrinkr .shr | 535,440 | 19.05 % | -26.71 % | 8.4 | 44.7 |
| xz -9 | 492,276 | 17.51 % | -32.62 % | 3.5 | 90.8 |

From CI ([run 46882141281](https://github.com/v1d1tt/Shrinkr/actions/runs/46882141281), ubuntu-24.04: GNU gzip 1.12, bzip2 1.0.8, xz 5.4.5, zopfli from Ubuntu). Each run writes the full per-file table to its summary.

Shrinkr's `.shr` is behind `bzip2 -9` on the smallest files (`grammar.lsp`, `xargs.1`): its frequency tables cost more bytes there than bzip2's code lengths. Max mode is slow by design, like zopfli; fast mode stays the default.

### Canterbury Corpus (fast mode against `gzip -6`)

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

Measured on macOS with Apple gzip 487 (`scripts/canterbury.sh`); CI runs the same script against GNU gzip on Linux and fails above +1 %.

### CRC-32 speed (MB/s, 64 MB of random bytes)

| Build | Byte table | Slicing-by-8 |
|---|---:|---:|
| Native (the owner's Mac, clang Release build) | 534 | 2,432 |
| WebAssembly in Node | 499 | 2,133 |
| WebAssembly with SIMD (`-msimd128`) | 499 | 2,127 |

SIMD does not help here (table lookups do not vectorize), so the extension ships the plain WebAssembly build, which runs in every browser. Run with `npm run bench:crc`.

## How it works

```
popup.html / popup.ts      compress tab (fast | max) | verify tab, .gz and .shr results, downloads (blob links)
        |                  max mode on a file over 2 MiB: hand the file to a tab (IndexedDB), run it there
        | ArrayBuffer (transferred, not copied)
        v
worker.ts                  loads shrinkr.mjs once
        |                  compress: .gz (fast: 1 MB parts; max: whole file) and .shr, then checks both
        |                  verify: decodes the .gz or .shr, SHA-256 of both (Web Crypto)
        v
shrinkr.wasm               C++ core: Deflater (fast), deflate_max (binary tree + optimal parse),
                           ShrWriter (SA-IS -> BWT -> MTF -> zero runs -> rANS), inflate, shr reader, CRC-32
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

The C++ tests need the zlib headers (`zlib1g-dev` on Ubuntu; included with Xcode on macOS). The benchmark (`npm run bench`) also needs `zopfli`, `bzip2` and `xz` on the path.

On macOS, build with Apple clang (the default). Homebrew GCC 16 builds the code without warnings, but 11 gzip tests then fail: a GCC and Apple linker issue puts wrong bytes in the gzip header (details in [docs/learning/03.md](docs/learning/03.md#gcc-16-on-macos)). GCC on Linux, which CI uses, is not affected.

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
| Differential: system `gunzip` and zlib open our `.gz` (fast and max mode); our decoder opens zlib's output at levels 0-9 and every strategy | CTest + zlib (tests only) | `npm run core:test` |
| The same C++ tests under AddressSanitizer and UndefinedBehaviorSanitizer | clang | CI |
| Fuzzing the `.gz` and `.shr` readers, 60 s each per PR | libFuzzer + ASan + UBSan | CI |
| Ratio within 1 % of `gzip -6` on the Canterbury Corpus (fast mode) | `scripts/canterbury.sh` | `npm run bench:canterbury` |
| Benchmark against `gzip -9`, zopfli, `bzip2 -9`, `xz -9`; fails unless max mode beats `gzip -9` | `shrinkr-bench` (`bench/`) | `npm run bench` (needs zopfli, bzip2, xz) |
| SA-IS against a naive suffix sort; the match finder against brute force | GoogleTest | `npm run core:test` |
| TypeScript, and the real wasm module checked with Node's zlib | Vitest 5.1 | `npm test` |
| End to end: load `dist/chrome`, compress (fast and max), check, both downloads, gunzip, verify tab with `.gz` and `.shr`, popup-to-tab hand-off | Playwright 1.65 | `npm run e2e` |
| Firefox manifest | web-ext 10.8 | `npm run lint:firefox` |

## Project layout

```
core/            C++23 library (include/, src/, tests/, fuzz/)
cli/             shrinkr-cli, the native command-line tool (gzip, gzip-max, gunzip, shr, unshr)
bench/           shrinkr-bench, the Canterbury benchmark
wasm/            C interface that the worker calls
web/src/         popup, worker and helpers (TypeScript)
web/manifests/   base manifest + one change file per browser
web/flags/       feature flags per browser
scripts/         build.ts (esbuild + wasm + one manifest per browser), canterbury.sh, crc-bench.mjs
e2e/             Playwright tests
docs/            PRD, ADRs, learning notes
```

## Stack

C++23 with CMake, Emscripten 7.0.1 (native wasm exceptions), TypeScript 7.0, esbuild 0.28, GoogleTest 1.18, zlib (tests only), libFuzzer, Vitest 5.1, Playwright 1.65, web-ext 10.8, GitHub Actions; gzip, zopfli, bzip2 and xz for the benchmark only. No compression library ships in the extension: every algorithm in it is in `core/`. The reasons for each choice are in [docs/adr](docs/adr) and [docs/learning](docs/learning).

## Credits

The page uses IBM Plex Sans and IBM Plex Mono (SIL Open Font License 1.1), bundled through Fontsource.

Shrinkr began as a team project for SSE (Society of Software Engineers), DTU. Version 2 is a solo rebuild.
