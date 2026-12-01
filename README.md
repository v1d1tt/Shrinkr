# Shrinkr

A private file compressor that runs inside your browser. Your files never leave your computer: there is no server, no account and no network request. The compression code is my own C++, compiled to WebAssembly, and one repo builds the extension for Chrome, Edge, Firefox and Safari.

## Status

Version 2 is a rebuild, in six slices ([PRD](docs/PRD.md)). Slice 1, the walking skeleton, is done:

- The C++ core writes a valid `.gz` file with DEFLATE "stored" blocks and a CRC-32 checksum. Stored blocks do not compress yet, so the output is 18 bytes plus 5 bytes per 64 KB larger than the input. Real compression comes in slice 2.
- The popup sends the file to a background worker, the worker runs the core in WebAssembly, and you download the result.
- "Open in tab" moves the page into a full browser tab.
- Tested by hand: Firefox keeps the popup open while its file picker is open; Safari loads the build as a temporary extension.
- CI runs the C++ tests, a `gunzip` check, the TypeScript tests, a Firefox manifest lint and an end-to-end test that loads the real Chrome extension.

## How it works

```
popup.html / popup.ts      pick a file, show results, download (blob link)
        | ArrayBuffer (transferred, not copied)
        v
worker.ts                  loads shrinkr.mjs once, feeds the file in 1 MB parts
        |
        v
shrinkr.wasm               C++ core: GzipWriter (stored blocks) + CRC-32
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
| C++ unit and round-trip tests | GoogleTest 1.18 | `npm run core:test` |
| Our `.gz` opens in the system `gunzip` | CTest script | `npm run core:test` |
| TypeScript, and the real wasm module checked with Node's zlib | Vitest 5.1 | `npm test` |
| End to end: load `dist/chrome`, compress, download, gunzip | Playwright 1.65 | `npm run e2e` |
| Firefox manifest | web-ext 10.8 | `npm run lint:firefox` |

## Project layout

```
core/            C++23 library (include/, src/, tests/)
cli/             shrinkr-cli, the native command-line tool
wasm/            C interface that the worker calls
web/src/         popup, worker and helpers (TypeScript)
web/manifests/   base manifest + one change file per browser
web/flags/       feature flags per browser
scripts/build.ts build script: esbuild + wasm + one manifest per browser
e2e/             Playwright tests
docs/            PRD, ADRs, learning notes
```

## Stack

C++23 with CMake, Emscripten 7.0.1, TypeScript 7.0, esbuild 0.28, GoogleTest 1.18, Vitest 5.1, Playwright 1.65, web-ext 10.8, GitHub Actions. The reasons for each choice are in [docs/adr](docs/adr) and [docs/learning](docs/learning).

## Credits

The page uses IBM Plex Sans and IBM Plex Mono (SIL Open Font License 1.1), bundled through Fontsource.

Shrinkr began as a team project for SSE (Society of Software Engineers), DTU. Version 2 is a solo rebuild.
