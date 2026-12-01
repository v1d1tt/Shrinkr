# ADR 0002: One repo, four browser builds

Date: 2026-12-01. Status: accepted.

## Context

The owner wants Shrinkr in Chrome, Edge, Firefox and Safari, with a budget of at most 1 USD. The browsers share the WebExtensions API but differ in manifest keys and in some web features (for example WebCodecs inside a Safari extension).

## Options

| Option | For | Against |
|---|---|---|
| One repo per browser | Simple per repo | Code copied four times; fixes drift apart |
| An extension framework (WXT, Plasmo) | Less build code | Hides the manifest differences that the owner should be able to explain |
| **One repo, own build script, per-browser manifest changes** | One code base; every difference is written in one small file | We maintain about 100 lines of build code |

## Decision

One base `manifest.json` plus one small change file per browser in `web/manifests/`. `scripts/build.ts` bundles the page with esbuild, copies the wasm files and writes `dist/chrome`, `dist/edge`, `dist/firefox` and `dist/safari`. A feature flag file per browser can switch off a feature that fails in that browser. The README lists every switched-off feature with its reason.

## Consequences

- CI tests the Chrome build end to end and lints the Firefox build. Safari is checked by hand with `docs/safari-check.md`, because Safari does not run in Linux CI.
- Distribution costs 0 USD: GitHub Release ZIPs, Firefox Add-ons and Edge Add-ons, and a temporary or self-built Safari extension.
