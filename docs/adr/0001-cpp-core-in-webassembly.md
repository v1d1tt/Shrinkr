# ADR 0001: C++ core compiled to WebAssembly

Date: 2026-12-01. Status: accepted.

## Context

Browser extensions run only JavaScript and WebAssembly. Version 1 called JavaScript libraries (fflate, UPNG.js, lamejs, ffmpeg.wasm) for every algorithm, so it showed no algorithm work of its own. The owner wants the project to show DSA skill in a typed language.

## Options

| Option | For | Against |
|---|---|---|
| Keep JavaScript libraries | Least work | No own algorithms; the reason for the rebuild is lost |
| Own algorithms in TypeScript | One language | Slower; no native build for fuzzing and benchmarks |
| Rust to WebAssembly (wasm-pack) | Memory safety; on the owner's resume wish list | The owner studies DSA in C++; Rust would teach a language, not algorithms |
| **C++ to WebAssembly (Emscripten)** | The owner's DSA language; the same code builds natively for GoogleTest, libFuzzer and benchmarks | Manual memory safety; we reduce the risk with sanitizers and fuzzing |

## Decision

C++23 core library, built two ways: natively with CMake (CLI, tests, fuzzing, benchmarks) and with Emscripten 7 as an ES module (`shrinkr.mjs` + `shrinkr.wasm`) that a worker loads. The extension page stays in TypeScript.

## Consequences

- The extension's content security policy needs `'wasm-unsafe-eval'`.
- Every reader of untrusted files (inflate, PNG, FLAC, MP4) gets a fuzz target that runs in CI with AddressSanitizer.
- Lossy audio and video codecs come from the browser (WebCodecs), not from our C++ (PRD G1).
