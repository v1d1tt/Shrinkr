# ADR 0003: Native WebAssembly exceptions for decoder errors

Date: 2026-12-02. Status: accepted.

## Context

The decoder (`core/src/inflate.cpp`) reads untrusted files. Deep inside the Huffman and bit-reading code it must stop at the first bad byte and report why. The C++ code does this with an exception (`DecodeError`) that the top-level `inflate_raw` / `gunzip` catch and turn into an error result.

Emscripten turns C++ exceptions off by default: a `throw` aborts the whole wasm module. The first Vitest run with a damaged file showed this (`RuntimeError: Aborted`). It also means the `try/catch` blocks in the slice 1 bindings never worked in the browser.

## Options

| Option | For | Against |
|---|---|---|
| Error codes through every function | No exception runtime | Every call in the hot decode loop checks a result; easy to forget one, which the fuzzer would find as a crash |
| Emscripten JavaScript-based exceptions (`-fexceptions`) | Runs in every wasm engine | Slow: every call that may throw goes through JavaScript |
| **Native wasm exceptions (`-fwasm-exceptions`)** | Fast; the same C++ as the native build | Needs the WebAssembly exception-handling feature: Chrome 95, Firefox 100, Safari 15.2 and later |

## Decision

Compile and link the core with `-fwasm-exceptions` (CMake, `PUBLIC` on `shrinkr_core` so every wasm target gets it). The minimum browser versions are below the ones the manifests already target.

## Consequences

- One error path in C++ for native and wasm builds; fuzzing the native build tests the same logic.
- A browser without wasm exception handling cannot load the module at all. All four target browsers have it; Safari was checked by hand on 2026-12-02.
