# Shrinkr

A private file compressor that runs inside your browser. Your files never leave your computer: there is no server, no account and no network request. The compression code is my own C++, compiled to WebAssembly, and one repo builds the extension for Chrome, Edge, Firefox and Safari.

## Demo

https://github.com/user-attachments/assets/7083a071-c94f-40b6-a718-8ddd135542c3

<p>
<img src="docs/screenshots/compress.png" width="32%" alt="Compress tab: alice29.txt as a .gz and a .shr, with size bars and a MATCH check">
<img src="docs/screenshots/image.png" width="32%" alt="Image tab: a photo made into a JPEG of at most 300 kB, SSIM 0.9578">
<img src="docs/screenshots/media.png" width="32%" alt="Media tab: a phone clip re-encoded to at most 1.0 MB, and read back">
</p>

The real extension in Chrome. Left: `alice29.txt` (152,089 B) becomes a 54,369 B `.gz` and a 43,326 B `.shr`, and both decode back to the original. Middle: a 3024 x 4032 photo becomes a JPEG of 298,613 B, under a 300 kB target, with SSIM 0.958. Right: a 7 s phone clip is re-encoded to 900,861 B, under a 1.0 MB target, and Shrinkr's MP4 reader finds every frame.

## Features

Version 0.2.0 is released. The design is in the [PRD](docs/PRD.md).

- **Compress, three results side by side:** a file becomes a standard `.gz`, a `.shr` (my own format) and a `.zip`, and the page shows them as size bars against the original, with ratio, time and check below. Several files picked at once go into one `.zip`, because `.gz` and `.shr` hold one file each.
- **`.gz`, fast mode:** hash chains and lazy matching, length-limited Huffman codes from package-merge, and the smallest of the three block types for each block. Already-compressed data is detected by its byte entropy and stored without a search.
- **`.gz`, max mode:** a binary-tree match finder, optimal parsing as a shortest path with 5 cost-model passes, and block splitting. 8.2 % smaller than `gzip -9` on the Canterbury Corpus, within 0.2 % of zopfli, and still a normal `.gz`.
- **`.shr`:** SA-IS suffix array (linear time), Burrows-Wheeler transform, move-to-front, zero-run coding and rANS with up to 16 frequency tables per block; a CRC-32 per block ([format](docs/adr/0004-shr-file-format.md)). Smaller than `bzip2 -9` in total.
- **`.zip`:** my own ZIP writer and reader (PKWARE APPNOTE, no ZIP64, so each file and the archive stay under 4 GiB). Each file is DEFLATE from the fast or max mode above, or stored when DEFLATE would make it larger; names are UTF-8 and keep the file's date. Windows, macOS and Linux open it with no extra app.
- **Verify:** my own decoders read `.gz` and `.shr` (chosen by the first bytes), and the page compares the result with the original by SHA-256. Every compress is checked this way at once (the `.zip` with my own ZIP reader, which checks each CRC-32, then the names, sizes and SHA-256 of all files); the verify tab checks any file against any original, including `.gz` files made by other tools.
- **Long jobs:** max mode on a file over 2 MiB moves from the popup to a full tab before it starts, because a popup that loses focus stops its job. The file goes with it (IndexedDB, no permission needed); if no tab takes it, the next Shrinkr page deletes it after one minute.
- **Checks:** the system `gunzip` and zlib open our `.gz` files in both modes; our decoder opens zlib's output at every level; SA-IS is checked against a naive suffix sort; the `.gz`, `.shr` and ZIP readers are fuzzed with libFuzzer, AddressSanitizer and UndefinedBehaviorSanitizer on every PR.
- **Images, PNG lossless:** my own PNG reader and writer. The writer tries the lossless reductions (no alpha when it is always 255, gray, a palette in two orders, the smallest bit depth, a key colour instead of an alpha channel, no metadata) and eight row-filter strategies, then compresses the best two with max mode. The pixels match the input exactly; within 1.8 % of `zopflipng -m` on three test images, and smaller on the photo.
- **Images, PNG lossy:** a palette of 2-256 colours from median cut and k-means, nearest colours from a k-d tree, Floyd-Steinberg dithering.
- **Images, JPEG:** a baseline encoder (YCbCr, 4:2:0, AAN DCT, zigzag, run-length) with per-image Huffman tables from package-merge (6-14 % smaller than the standard tables) and trellis quantization (+0.1 to +0.5 dB at the same file size). Target mode finds the quality for "at most N bytes" or "SSIM at least S" by binary search and lands within 5 % of a size target. Every result shows SSIM and PSNR; for JPEG they are measured on the browser's own decode of the file.
- **Audio, lossless (WAV to FLAC):** my own FLAC encoder. Per block of 4 096 samples it tries constant, verbatim, fixed predictors 0-4 and LPC orders 1-12 (Tukey window, autocorrelation, Levinson-Durbin, quantized coefficients), costs every candidate in bits and keeps the smallest. Stereo: left/right, left/side, right/side and mid/side are all costed. Residuals use Rice codes with a bottom-up partition search. The MD5 in the header is my own C++ (Web Crypto has no MD5). Within 0.1 % of `flac -8` on the test audio (table below).
- **FLAC check:** my own FLAC decoder reads the new file back (every CRC-8, CRC-16 and the MD5) and compares the samples with the WAV by SHA-256. The media tab also checks any `.flac` against its WAV.
- **Video and audio, lossy:** my C++ MP4 box parser reads only the box headers and the `moov` box (with `File.slice`, so a large file is never loaded whole) and builds the full sample table. The browser's own codecs (WebCodecs) decode and re-encode H.264; a binary search on the bitrate, measured on three short clips, fits a target size. If no bitrate fits, the result says so and gives the real size. Audio in a video is copied as it is. WAV or M4A audio becomes M4A with AAC or Opus, whichever the browser offers.
- **MP4 fast start, lossless:** my C++ muxer works out the `moov` size first, so `moov` goes before the media data and the file can play while it downloads. With no re-encode, every frame stays the same (checked with FFmpeg); the output is made of slices of the input file, so nothing is copied.
- **Media checks:** `flac -t` accepts our FLAC; FFmpeg decodes our MP4 to the same frames; the FLAC, WAV header and MP4 readers are fuzzed on every PR; a player under each result shows that the file plays in the browser you use.
- **Release:** a version tag (`v0.2.0`) starts a workflow that builds the four browsers and attaches `shrinkr-chrome.zip`, `shrinkr-edge.zip`, `shrinkr-firefox.zip` and `shrinkr-safari.zip` (plus a source ZIP for store reviewers) to a [GitHub Release](https://github.com/v1d1tt/Shrinkr/releases). The workflow stops if the tag does not match the manifest version.
- "Open in tab" moves the page into a full browser tab. Video jobs move to a tab before they start, with the file. Tested by hand in Chrome, Firefox and Safari. In Safari the icon always opens a full tab, because a Safari extension popup cannot save a file (its download link does nothing) and cannot close itself; see [browser differences](#browser-differences).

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

### FLAC against `flac -8`

Test audio from `shrinkr-cli test-wav` (made by my own code, so no file is stored in git). `flac -8` with `--no-padding --no-seektable`; its files still carry a small vendor comment.

| Audio | PCM bytes | `flac -8` | Shrinkr | Difference |
|---|---:|---:|---:|---:|
| music: stereo 16-bit 44.1 kHz, 3 s | 529,200 | 263,116 | 263,286 | +0.06 % |
| noise: stereo white noise | 529,200 | 509,089 | 509,044 | -0.01 % |
| hires24: stereo 24-bit 96 kHz sweep | 1,152,000 | 679,724 | 680,215 | +0.07 % |
| surround: 6 channels 16-bit 48 kHz | 1,152,000 | 170,313 | 159,580 | -6.30 % |
| mono8: 8-bit 22.05 kHz sweep | 44,100 | 14,094 | 13,755 | -2.41 % |
| silence | 529,200 | 550 | 506 | -8.00 % |

CI fails if any file is more than 2 % larger than `flac -8` (`core/tests/flac_diff.cmake`). Speed (native Release build, the owner's Mac): 60 s of stereo 44.1 kHz audio in 0.72 s, about 80 times real time; `flac -8` takes 0.15 s, with SIMD code that Shrinkr does not have.

### Images: speed in WebAssembly

1920 x 1280 photo, Node on the owner's Mac. Jobs that can take seconds (lossless PNG and JPEG targets over 1 MiB, anything over 4 MiB) start in a full tab.

| Job | Time |
|---|---:|
| JPEG, quality 80 | 0.2 s |
| JPEG, at most 100,000 B (13 encodes) | 0.9 s |
| JPEG, SSIM at least 0.98 (13 encodes) | 2.2 s |
| PNG lossless (16 trials, 2 in max mode) | 9.8 s |
| PNG lossy, 256 colours, dithered | 12.7 s |

### CRC-32 speed (MB/s, 64 MB of random bytes)

| Build | Byte table | Slicing-by-8 |
|---|---:|---:|
| Native (the owner's Mac, clang Release build) | 534 | 2,432 |
| WebAssembly in Node | 499 | 2,133 |
| WebAssembly with SIMD (`-msimd128`) | 499 | 2,127 |

SIMD does not help here (table lookups do not vectorize), so the extension ships the plain WebAssembly build, which runs in every browser. Run with `npm run bench:crc`.

## How it works

```
popup.html / popup.ts      compress tab (fast | max, one or more files) | verify tab | image tab, results, downloads (blob links)
        |                  max mode on a file over 2 MiB: hand the file to a tab (IndexedDB), run it there
        | ArrayBuffer (transferred, not copied)
        v
worker.ts                  loads shrinkr.mjs once
        |                  compress: .gz (fast: 1 MB parts; max: whole file), .shr and .zip, then checks each
        |                  several files: one .zip only (each file whole), checked file by file
        |                  verify: decodes the .gz or .shr, SHA-256 of both (Web Crypto)
        |
media-worker.ts            media tab: WAV -> FLAC (1 MB parts) and the FLAC check; MP4 box headers, then
        |                  moov only (File.slice); fast-start remux; H.264 re-encode and AAC/Opus with
        |                  WebCodecs; our muxer writes the file, the page joins it as a Blob
        v
shrinkr.wasm               C++ core: FLAC encoder and decoder, MD5, MP4 box parser and muxer, Deflater (fast), deflate_max (binary tree + optimal parse),
                           ShrWriter (SA-IS -> BWT -> MTF -> zero runs -> rANS), inflate, shr reader, CRC-32

image-panel.ts -> image-worker.ts (its own copy of shrinkr.wasm)
                           PNG input: our PNG reader; other input: createImageBitmap + OffscreenCanvas
                           png: reductions x 8 filter strategies -> max mode; check: same pixels
                           png lossy: median cut -> k-means -> k-d tree + dithering -> palette PNG; SSIM, PSNR
                           jpeg: DCT once, then bisection on quality; the browser decodes the result for SSIM, PSNR
```

The extension asks for no permissions. Its content security policy is `script-src 'self' 'wasm-unsafe-eval'; object-src 'none'; connect-src 'self'`: only its own scripts run, WebAssembly may compile, and the pages can make network requests only to the extension itself (which loads `shrinkr.wasm`). CI runs `npm audit --omit=dev --audit-level=high`, every GitHub Action is pinned to a commit SHA, and Dependabot proposes updates for npm and for the actions. Patch and minor updates merge by themselves when CI passes; major updates wait for a manual check.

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

The C++ tests need the zlib headers (`zlib1g-dev` on Ubuntu; included with Xcode on macOS), and the media tests need `flac` and `ffmpeg` (`brew install flac ffmpeg`, or `apt install flac ffmpeg`). The benchmark (`npm run bench`) also needs `zopfli`, `bzip2` and `xz` on the path. The image tests need the libpng and libjpeg headers (`libpng-dev libjpeg-dev` on Ubuntu; `brew install libpng jpeg-turbo` on macOS), as reference decoders only.

On macOS, build with Apple clang (the default). Homebrew GCC 16 builds the code without warnings, but 11 gzip tests then fail: a GCC and Apple linker issue puts wrong bytes in the gzip header (details in [docs/learning/03.md](docs/learning/03.md#gcc-16-on-macos)). GCC on Linux, which CI uses, is not affected.

```bash
npm run wasm:build
```

```bash
npm run build
```

`npm run build` writes `dist/chrome`, `dist/edge`, `dist/firefox` and `dist/safari`.

## Install

Download the ZIP for your browser from the newest [release](https://github.com/v1d1tt/Shrinkr/releases) and unzip it. No store account and no payment are needed.

| Browser | Steps |
|---|---|
| Chrome | Unzip `shrinkr-chrome.zip`. `chrome://extensions`, turn on Developer mode, Load unpacked, pick the folder |
| Edge | Unzip `shrinkr-edge.zip`. `edge://extensions`, turn on Developer mode, Load unpacked, pick the folder |
| Firefox | `about:debugging#/runtime/this-firefox`, Load Temporary Add-on, pick `shrinkr-firefox.zip` (no unzip needed) |
| Safari | Unzip `shrinkr-safari.zip`. Settings > Advanced > Show features for web developers; then Settings > Developer > Add Temporary Extension, pick the folder |

The listing text and privacy statement for Firefox Add-ons and Edge Add-ons are in [docs/store-listing.md](docs/store-listing.md). Before each release, Safari is checked by hand with [docs/safari-check.md](docs/safari-check.md).

### Make a release

Raise `version` in `web/manifests/base.json` and `package.json`, merge, then push a tag (git 2.54):

```bash
git tag v0.2.0
```

```bash
git push origin v0.2.0
```

To make the same ZIPs locally after `npm run build`: `npm run package` (Info-ZIP `zip` 3.0).

## Load a local build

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
| Safari | The build has no popup: the toolbar icon opens the page in a full tab (a background script does it) | In a Safari extension popup the download link does nothing. In a tab it works (tested on 2026-12-02). An earlier version opened the popup and then moved to a tab; Safari kept both open, because `window.close()` does not close its popups. |

Audio and video work in Safari 27 with no flag; two Safari behaviours are handled in the shared code (tested by hand on 2026-12-02 with the codec check page):

- **H.264:** Safari says it supports the Main and High profiles, but with frame reordering its encoder never finishes (`flush()` never returns). Before a video job Shrinkr runs a short test encode of each setting with a 3 s limit and uses the first that works: in Safari that is High without frame reordering; in Chrome, High with it.
- **AAC:** Safari's encoder gives a whole MPEG-4 ES descriptor where WebCodecs asks for the AAC config; Shrinkr takes the config out of it (a test uses Safari's exact bytes).

## Tests

| Layer | Tool | Command |
|---|---|---|
| C++ unit tests and round-trip property tests on random inputs | GoogleTest 1.18 | `npm run core:test` |
| Differential: system `gunzip` and zlib open our `.gz` (fast and max mode); our decoder opens zlib's output at levels 0-9 and every strategy | CTest + zlib (tests only) | `npm run core:test` |
| The same C++ tests under AddressSanitizer and UndefinedBehaviorSanitizer | clang | CI |
| Fuzzing the `.gz`, `.shr`, ZIP, PNG, FLAC (with the WAV header reader) and MP4 readers, 60 s each per PR | libFuzzer + ASan + UBSan | CI |
| Differential: Info-ZIP `unzip -t` and Python's `zipfile` open our ZIP (fast and max mode, stored and DEFLATE entries); our reader opens Python's ZIPs; zlib inflates each entry | CTest + unzip + Python, Vitest | `npm run core:test`, `npm test` |
| The WAV reader in the real wasm module (32-bit `size_t`): a chunk size that wraps the offset ends with an error, not an endless loop | Vitest 5.1 (worker thread with a time limit) | `npm test` |
| Differential: `flac -t` accepts our FLAC (CRCs and MD5); `flac -d` of ours and our decoder on `flac -8` output give back the exact samples; size within 2 % of `flac -8` | CTest + xiph flac | `npm run core:test` |
| Differential: FFmpeg makes MP4s (B-frames, AAC, Opus, video only); our fast-start remux decodes to the same frames (framemd5) with moov first | CTest + FFmpeg | `npm run core:test` |
| Differential: our PNG reader on libpng's files (every colour type, bit depth, interlace); libpng reads ours; libjpeg-turbo decodes our JPEG | CTest + libpng, libjpeg (tests only) | `npm run core:test` |
| k-d tree against brute force; fast SSIM against the definition; JPEG targets within 5 % | GoogleTest | `npm run core:test` |
| Ratio within 1 % of `gzip -6` on the Canterbury Corpus (fast mode) | `scripts/canterbury.sh` | `npm run bench:canterbury` |
| Benchmark against `gzip -9`, zopfli, `bzip2 -9`, `xz -9`; fails unless max mode beats `gzip -9` | `shrinkr-bench` (`bench/`) | `npm run bench` (needs zopfli, bzip2, xz) |
| SA-IS against a naive suffix sort; the match finder against brute force | GoogleTest | `npm run core:test` |
| TypeScript, and the real wasm module checked with Node's zlib | Vitest 5.1 | `npm test` |
| The job state machine of the compress, verify and image panels: every state against every event, in a table | Vitest 5.1 | `npm test` |
| End to end: a hand-off that no tab took is deleted from IndexedDB when a page loads | Playwright 1.65 | `npm run e2e` |
| End to end, media tab: WAV to FLAC (`flac -t` on the download), FLAC check, MP4 fast start (FFmpeg framemd5), H.264 re-encode to a target in the tab (ffprobe), WAV to M4A; the codec check page | Playwright 1.65 | `npm run e2e` |
| End to end: load `dist/chrome`, compress (fast and max), check, the three downloads, gunzip and unzip, several files into one `.zip`, verify tab with `.gz` and `.shr`, popup-to-tab hand-off; image tab: lossless PNG read back by Node's zlib, a JPEG size target scored on Chrome's decode, a JPEG as input | Playwright 1.65 | `npm run e2e` |
| Firefox manifest | web-ext 10.8 | `npm run lint:firefox` |
| Safari, by hand before each release | [check list](docs/safari-check.md) | - |

## Project layout

```
core/            C++23 library (include/, src/, tests/, fuzz/)
cli/             shrinkr-cli, the native command-line tool (gzip, gzip-max, gunzip, shr, unshr, zip, zip-max, unzip, flac, unflac, remux, mp4-info, test-wav, png, png-lossy, jpeg)
bench/           shrinkr-bench, the Canterbury benchmark
wasm/            C interface that the worker calls
web/src/         popup, worker and helpers (TypeScript)
web/manifests/   base manifest + one change file per browser
web/flags/       feature flags per browser
scripts/         build.ts (esbuild + wasm + one manifest per browser), package.sh (release ZIPs), canterbury.sh, crc-bench.mjs, png-seeds.py
e2e/             Playwright tests
docs/            PRD, ADRs, learning notes
```

## Stack

C++23 with CMake, Emscripten 7.0.1 (native wasm exceptions), TypeScript 7.0, esbuild 0.28, WebCodecs (the browser's H.264, AAC and Opus codecs), GoogleTest 1.18, zlib, libpng, libjpeg-turbo, xiph flac and FFmpeg (tests only), libFuzzer, Vitest 5.1, Playwright 1.65, web-ext 10.8, GitHub Actions and GitHub Releases (the `gh` CLI); gzip, zopfli, bzip2 and xz for the benchmark only. No compression library ships in the extension: every algorithm in it is in `core/`. The reasons for each choice are in [docs/adr](docs/adr) and [docs/learning](docs/learning).

## License

Shrinkr is under the [Mozilla Public License 2.0](LICENSE). You may use it in any project, open or closed. If you change Shrinkr's own files and share the result, those changed files must stay under MPL-2.0 and be published.

## Credits

All test audio and video is made at test time by my own code (`shrinkr-cli test-wav`) or by FFmpeg's built-in test sources (`testsrc2`, `sine`); no media file is stored in the repo.

The benchmark files are the [Canterbury Corpus](https://corpus.canterbury.ac.nz/) (Ross Arnold and Tim Bell, University of Canterbury). `scripts/canterbury.sh` downloads them at test time; they are not stored in the repo.

The page uses IBM Plex Sans and IBM Plex Mono (SIL Open Font License 1.1, Copyright 2019 IBM Corp.), bundled through Fontsource; each build ships the license text in `fonts/`. The test images are made by code in the tests (gradients, discs, patterns, noise); the repo holds no image files.

Shrinkr began as a team project for SSE (Society of Software Engineers), DTU. Version 2 is a solo rebuild.
