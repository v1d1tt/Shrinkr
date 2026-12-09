# Shrinkr: Product Requirements (v2)

Status: approved by the owner, 2026-12-01.
Owner: Vidit Arora (solo rebuild).

## 1. Summary

Shrinkr is a browser extension that compresses and decompresses files on the user's own machine. No file leaves the computer. Version 2 is a rebuild. All the compression algorithms are written in C++ by the owner and compiled to WebAssembly. One repo builds the extension for Chrome, Edge, Firefox and Safari.

The project has two purposes:

1. A useful, private file compressor for text, images, audio and video.
2. A clear demonstration of data structures and algorithms in C++, with tests and benchmarks that a reviewer can run.

## 2. Goals and non-goals

### Goals

- G1. Every compression and decompression algorithm in the core is our own C++ code. Exception: lossy audio and video codecs (H.264, AAC, Opus) come from the browser (WebCodecs). Our code reads and writes their containers.
- G2. Standard output formats where a standard exists (`.gz`, `.png`, `.jpg`, `.flac`, `.mp4`, `.m4a`), so that other tools can check our output.
- G3. Our gzip output is smaller than `gzip -9` on the Canterbury Corpus. CI measures this and publishes it.
- G4. The same C++ builds as a native command-line tool (`shrinkr-cli`) for tests, fuzzing and benchmarks.
- G5. Works in Chrome, Edge, Firefox and Safari from one code base. A feature is switched off in one browser only after we have tried to make it work there and have written down why it failed.
- G6. Total cost is at most 1 USD. No paid store account.

### Non-goals

- No server, no accounts, no analytics, no network requests.
- No own H.264, AAC or Opus encoder. These are too large for one person and are not the DSA focus.
- No iOS or iPadOS Safari build. Apple requires an Xcode app and a paid account to ship there.
- No Chrome Web Store listing (5 USD fee) and no Safari App Store listing (99 USD a year).

## 3. User story

1. The user clicks the Shrinkr icon. The Shrinkr popup opens. Long jobs move to a full tab (see decision D7).
2. The user drops a file or picks one.
3. Shrinkr detects the type from the file's first bytes, not from its name. It offers the modes that fit: lossless, or lossy with a target.
4. Compression runs in a background worker. The page shows progress and a Cancel button.
5. The page shows the original size, the new size, the ratio, the time, and the quality score for lossy modes (SSIM and PSNR).
6. The user downloads the result.
7. **Verify:** the user drops a compressed file and its original. Shrinkr decompresses it with our own decoder and shows a SHA-256 match (lossless) or the quality scores (lossy).

## 4. Owner decisions (agreed 2026-12-01)

| # | Decision |
|---|---|
| D1 | Core language: C++ (C++23), compiled to WebAssembly with Emscripten. ADR 0001. |
| D2 | Extension page: plain TypeScript, bundled with esbuild, plus a short build script of our own. No UI framework. |
| D3 | Scope: text and any file, images, audio and video. |
| D4 | One repo, four builds: `dist/chrome`, `dist/edge`, `dist/firefox`, `dist/safari`. ADR 0002. |
| D5 | Distribution: ZIPs on GitHub Releases, Firefox Add-ons and Edge Add-ons (both free), Safari as a temporary or self-built extension. No `.crx` in git. |
| D6 | Repo cleanup: remove the old code, `lib/`, `Shrinkr.crx` and the large samples in a normal commit. No history rewrite. |
| D7 | Popup by default, plus an "Open in tab" button that moves the same page into a full tab. Video jobs and max mode on large files move to the tab before they start, because a popup closes when it loses focus and that stops the job. If a test shows that the Firefox file picker closes the popup, the Firefox build always opens the tab. |

## 5. Algorithms (core scope)

The choices below go past the textbook versions. Each one names the reason a senior engineer would pick it, and the cost in time and memory. n = input size in bytes.

### 5.1 Lossless, any file: DEFLATE to `.gz`

| Part | Choice | Why |
|---|---|---|
| Fast mode match finder | Hash chains on 3-byte prefixes, with lazy matching | The zlib method. Fast; a baseline to compare against. |
| Max mode match finder | **Binary-tree match finder** (as in LZMA "bt4") | Returns every useful match at a position in O(log w) average time, where w is the 32 KB window. Optimal parsing needs all matches, and hash chains only find them slowly. |
| Max mode parsing | **Optimal parsing as a shortest path in a DAG**: each byte position is a node, each literal or match is an edge, and the edge weight is its bit cost under the current Huffman lengths. Solve with dynamic programming, then rebuild the Huffman codes from the result and repeat 3-5 times. | Greedy and lazy parsing pick a match without knowing what it costs. This method is how Zopfli gets about 3-8 % smaller than `gzip -9` while the output stays a standard `.gz`. |
| Block splitting | Try split points and keep a split when the cost of two Huffman blocks is less than one | Data changes along a file; one table per block fits each part better. |
| Huffman code lengths | **Package-merge** (Larmore-Hirschberg) | Gives the best code that is still within DEFLATE's 15-bit limit. zlib uses a heuristic that is not always optimal. O(n·L) with L = 15. |
| Code assignment | Canonical Huffman | Only the lengths are stored in the file. |
| Decoder (inflate) | Two-level lookup tables | One table lookup decodes most symbols. |
| Checksum | CRC-32, slicing-by-8 tables | About 4-8 times faster than the byte-at-a-time table. A test compares the two with and without WebAssembly SIMD. |
| Incompressible data | Estimate the entropy of samples first; store already-compressed data (zip, jpg, mp4) in "stored" blocks | Saves time and never makes a file much larger. |

### 5.2 Lossless, second algorithm: BWT to `.shr` (our own format)

| Part | Choice | Why |
|---|---|---|
| Suffix array | **SA-IS** (Nong, Zhang and Chan, 2009) | Builds the suffix array in linear time O(n). Prefix doubling takes O(n log n). This is the strongest DSA piece in the project. |
| Transform | Burrows-Wheeler from the suffix array | Groups similar contexts, so the output has long runs. |
| Model | Move-to-front, then run-length coding of zeros | The standard bzip2 stages; they turn runs into small numbers. |
| Entropy coder | **rANS** (asymmetric numeral systems, Duda 2014) instead of Huffman | rANS spends fractional bits per symbol, so it beats Huffman on skewed data. zstd, LZFSE and JPEG XL use ANS. |
| Inverse | LF-mapping with a count array | O(n). |
| File format | Magic bytes, version, block size, original size, CRC-32 per block | We can find a damaged block, and a newer version can still read old files. |

The page shows the `.gz` and `.shr` results next to each other. The benchmark compares `.shr` with `bzip2 -9` and `xz -9`.

### 5.3 PNG (lossless, with an optional lossy mode)

| Part | Choice | Why |
|---|---|---|
| Lossless reductions | RGBA to RGB when every alpha is 255; RGB to grayscale when R = G = B; to a palette when there are 256 colors or fewer; smaller bit depth; zero the color of fully transparent pixels; drop metadata chunks | These often save more than better compression does. |
| Row filters | Try several strategies and keep the smallest result: one filter for all rows, minimum sum of absolute values, minimum entropy, and a per-row brute force that compresses each candidate | The minimum-sum rule is only a heuristic. Zopflipng shows that trying strategies wins. |
| Compression | Our max mode DEFLATE (5.1) | |
| Lossy mode | Palette quantization: median cut for the first palette, then **k-means** refinement (Voronoi iteration, as in pngquant), then **Floyd-Steinberg dithering** | Often gives a 60-80 % smaller PNG with little visible change. |
| Nearest color | **k-d tree** over the palette | Each pixel finds its nearest palette color in O(log k) average time, not O(k). |

### 5.4 JPEG (lossy)

| Part | Choice | Why |
|---|---|---|
| Encoder base | Baseline JPEG: YCbCr, 4:2:0 subsampling, AAN fast 8x8 DCT, quantization, zigzag order, run-length | The standard pipeline. |
| Huffman tables | **Optimized tables per image**: one pass to count symbols, then package-merge with a 16-bit limit | Usually about 5-10 % smaller than the default tables. It reuses the code from 5.1. |
| Quantization | **Trellis quantization**: dynamic programming over each block's coefficients to minimize distortion + λ·bits | The main method in mozjpeg. Smaller files at the same visual quality. |
| Target mode | **Binary search on the quality setting** to reach a target size ("under 200 KB") or a target SSIM ("SSIM ≥ 0.98") | File size and quality both change in one direction with the setting, so binary search needs about 7 encodes. |
| Quality measure | SSIM and PSNR, in C++ | SSIM follows human judgment better than PSNR. |

### 5.5 Audio, lossless: WAV to FLAC

| Part | Choice | Why |
|---|---|---|
| Prediction | Linear prediction (LPC): autocorrelation with a Tukey window, then **Levinson-Durbin** | O(N·p) per block for order p, not O(N·p²). |
| Order choice | Try orders 1-12 and keep the one with the fewest bits | |
| Stereo | Try left/side, right/side and mid/side, and keep the smallest | Most music has two very similar channels. |
| Residuals | Rice coding with a **partition search**: choose the best partition order bottom-up, merging the costs of child partitions | The libFLAC method; parameters fit each part of the block. |
| Check | MD5 of the audio, stored in the FLAC header. MD5 is our own C++ code, because Web Crypto has no MD5. | Any FLAC player can check our file. |

### 5.6 Audio and video, lossy: MP4 and M4A

| Part | Choice | Why |
|---|---|---|
| Codecs | The browser's encoders and decoders through WebCodecs: H.264 for video; AAC or Opus for audio, whichever the browser offers | G1 exception. Feature-detect at run time. |
| Container reader | Our C++ **MP4 box parser**: reads `moov`, builds the sample table (`stsz`, `stco`/`co64`, `stts`, `stss`) | It reads the file in parts with `File.slice`, so memory stays small however large the file is. |
| Container writer | Our C++ MP4 muxer. It works out the `moov` size before it writes, so `moov` goes at the front ("fast start") | The file can play while it downloads. |
| Size target | Binary search on bitrate, using a short sample of the video, to reach a target size | Same idea as 5.4. |
| Safari | Test WebCodecs inside the Safari extension first (slice 5). If it fails, only the Safari build drops this feature, with the reason in the README. | |

## 6. Stretch scope (after the core, if time allows)

- S1. **Parallel gzip:** split the input into blocks, compress them in several workers, and join them as one gzip stream (as `pigz` does). It needs no `SharedArrayBuffer`, so it works in Safari. Measure the speed-up per core.
- S2. **Lossless JPEG optimization:** decode only the entropy layer of an existing JPEG and write it again with optimized Huffman tables. The pixels stay exactly the same and the file is about 5-10 % smaller.
- S3. Progressive JPEG output.
- S4. A plain C++ SHA-256, compared with Web Crypto.

## 7. Architecture

```
core/            C++23 library: deflate, bwt, png, jpeg, flac, mp4, checksums
  tests/         GoogleTest unit, round-trip and property tests
  fuzz/          libFuzzer targets (inflate, .shr reader, PNG, FLAC, MP4 readers)
  bench/         benchmark program (Canterbury Corpus)
cli/             shrinkr-cli (native)
wasm/            Emscripten bindings -> shrinkr.mjs + shrinkr.wasm
web/             TypeScript: page, worker, type detection, UI
  manifests/     base manifest + one small change file per browser
scripts/build.ts own build script: esbuild + wasm copy + one manifest per browser
dist/<browser>/  build output (not in git)
```

- The **page** never runs compression itself. It sends the file to a **worker** with a transferable `ArrayBuffer` (no copy), and the worker calls the wasm module.
- The C++ API is **streaming**: each compressor accepts input in parts and produces output in parts, so large files need little memory. WebAssembly in the browser can use at most 4 GB, and we set a limit per file type after measuring it.
- **Permissions: none.** The old version asked for `<all_urls>` and `storage` and used neither. Downloads use a blob link from the page.
- Content security policy: `script-src 'self' 'wasm-unsafe-eval'; object-src 'none'; connect-src 'self'`. No `blob:` workers. This is one likely reason that the old version hung in Safari.
- Firefox manifest: `browser_specific_settings.gecko.id` and `data_collection_permissions: { required: ["none"] }`.

## 8. Quality evidence

| Check | Tool | When |
|---|---|---|
| Unit and round-trip tests: decompress(compress(x)) = x on fixed and random inputs | GoogleTest 1.18 | every PR |
| Differential tests: system `gunzip` opens our `.gz`; our inflate opens zlib's output; `flac -t` accepts our FLAC; a reference decoder opens our PNG and JPEG | CTest scripts | every PR |
| Fuzzing of every reader | libFuzzer + AddressSanitizer and UndefinedBehaviorSanitizer | 60 seconds per target on every PR; longer runs by hand |
| TypeScript units (type detection, state, formatting) | Vitest 5 | every PR |
| End to end: load the real extension, compress and verify each sample | Playwright 1.65 (Chromium) | every PR |
| Firefox manifest check | `web-ext lint` 10.8 | every PR |
| Safari | Manual check list in `docs/safari-check.md`, run on the owner's Mac | each release |
| Benchmark table (ratio, MB/s) against `gzip -9`, `bzip2 -9`, `xz -9`, `zopfli` | `bench/` + CI job | every PR to `main`; the table goes in the README |

## 9. Test data

- Remove the old samples. `Shoot Vol 1.mp3`, `isspiderman.jpeg` and `prithvi.mp4` may be copyrighted.
- Text: the Canterbury Corpus (a public test set for compression), downloaded by a script and not stored in git.
- Images, audio and video: generated by our own scripts (test patterns, gradients, noise, sine sweeps), plus short clips from openly licensed sources. Each one is credited in the README.

## 10. Distribution (total 0 USD)

- GitHub Releases: a CI workflow builds four ZIPs for each version tag.
- Firefox Add-ons and Edge Add-ons: free listings. The owner creates the accounts and does the submission.
- Chrome: "Load unpacked" from the release ZIP.
- Safari: Settings > Developer > Add Temporary Extension (removed when Safari quits), or build the Xcode wrapper from `safari-web-extension-converter` with a free Apple ID.

## 11. Docs

- The README presents Shrinkr as a solo project by the owner. The last line of the README says: "Shrinkr began as a team project for SSE (Society of Software Engineers), DTU. Version 2 is a solo rebuild." No new doc names any other society.
- Every slice adds `docs/learning/<slice>.md`: what was built, how the code flows, why each choice was made, and 2-3 interview questions with answers.
- The GitHub "forked from" label was removed on 2026-12-01 (Settings > Leave fork network). All commits were kept.

## 12. Slices (six, owner-approved 2026-12-01)

Each slice goes from C++ to wasm to the page and ends with a demo. One branch and one PR per slice. Issue #N is slice N, the branch is `slice/0N-name`, and the PR title is "Slice 0N: ...".

1. **Walking skeleton:** CMake project, gzip with stored blocks + CRC-32, wasm build, worker, bare popup with the "Open in tab" button, four browser builds, CI (GoogleTest, Vitest, Playwright, web-ext lint), cleanup of the old repo, new README. Loads in Safari as a temporary extension.
2. **DEFLATE and Verify:** fast mode (hash chains, lazy matching), package-merge, canonical Huffman, inflate with two-level tables; gunzip/zlib differential tests; first fuzz target; Verify flow on the page.
3. **Max mode and BWT:** binary-tree match finder, optimal parsing, block splitting; `.shr` with SA-IS, MTF, zero-run coding and rANS; side-by-side results; Canterbury benchmark in CI and README.
4. **Images:** PNG (lossless reductions, filter strategies, lossy quantization with k-means, k-d tree and dithering) and JPEG (baseline encoder, optimized Huffman, trellis quantization, SSIM/PSNR, target binary search).
5. **Audio and video:** a Safari WebCodecs test first; FLAC (Levinson-Durbin, stereo modes, Rice partitions, MD5, decoder for Verify); MP4 box parser and fast-start muxer, H.264 re-encode, AAC/Opus to M4A, bitrate binary search.
6. **Release:** release workflow with four ZIPs, Firefox and Edge submissions, Safari check list.

Then: UI direction choice (before slice 1's styling; options shown as rendered sketches), the state-machine pass, the architecture pass, the review, the demo video and the license.

## 13. Risks

| Risk | Plan |
|---|---|
| WebCodecs may not work inside a Safari extension | Test it at the start of slice 5; drop it only in the Safari build if it fails. |
| Max mode is slow (optimal parsing costs about 10-50 times more time than fast mode) | Fast mode is the default; max mode shows an estimated time. |
| Scope is large for one person | Slices 1-3 are the DSA core and come first. Slices 4 and 5 can each ship alone. Stretch items only after slice 6. |
| Firefox and Edge store review times | Submit early in slice 6; the GitHub ZIP is always available. |
| Wasm memory limit for large videos | Streaming API (section 7) and a measured size limit per type. |
