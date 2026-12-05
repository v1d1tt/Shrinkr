# Store listings: Firefox Add-ons and Edge Add-ons

Both stores are free. The owner creates the accounts and clicks submit. Chrome Web Store (5 USD fee) and the Apple App Store (99 USD a year) are not used.

## Listing text (both stores)

**Name:** Shrinkr

**Summary (under 132 characters):**
Compress files inside your browser. Nothing is uploaded: gzip, PNG, JPEG, FLAC and MP4, all on your own computer.

**Description:**

Shrinkr compresses files on your own computer. There is no server and no account, and the extension makes no network request.

- Any file: a standard `.gz` or `.zip` (fast or max mode; several files can go into one `.zip`) and Shrinkr's own `.shr` format, side by side, with size, ratio and time.
- Images: lossless PNG (smaller files, the same pixels), lossy PNG with a colour palette, and JPEG to a size or quality target.
- Audio and video: WAV to FLAC (lossless), WAV or M4A to AAC or Opus, MP4 fast start, and H.264 re-encode to a target size.
- Every result is checked: Shrinkr decodes its own output and compares it with the original (SHA-256 for lossless files, SSIM and PSNR for lossy ones).

All compression code is open source C++ compiled to WebAssembly: https://github.com/v1d1tt/Shrinkr

**Category:** Firefox: "Other". Edge: "Productivity".

**Support site / homepage:** https://github.com/v1d1tt/Shrinkr

## Privacy statement (both stores)

> Shrinkr collects no data. Files you open stay on your computer and are never uploaded. The extension makes no network requests, uses no analytics and asks for no permissions. A file that moves from the popup to a full tab is kept for that moment in the extension's own browser storage (IndexedDB) on your computer. It is deleted when the tab reads it, or after one minute if no tab does.

Firefox: the manifest already says `data_collection_permissions: { required: ["none"] }`.
Edge: in "Properties", answer "No" to "Does your extension collect personal data?".

## Firefox Add-ons: steps for the owner

1. Download `shrinkr-firefox.zip` and `shrinkr-source.zip` from the newest GitHub Release.
2. Open https://addons.mozilla.org/developers/ and sign in or create a free Mozilla account.
3. Click "Submit a New Add-on". Choose "On this site" (listed).
4. Upload `shrinkr-firefox.zip`. The validator runs the same checks as `web-ext lint`.
5. When it asks "Do you need to submit source code?", answer **Yes** (esbuild bundles the TypeScript and Emscripten compiles the C++). Upload `shrinkr-source.zip`. Its README has the build steps ("Build from a fresh clone").
6. Paste the name, summary, description, category and privacy statement from this file. License: the one in `LICENSE`.
7. Click "Submit Version". The review can take a few days. The add-on gets a page on addons.mozilla.org when it passes.

## Edge Add-ons: steps for the owner

1. Download `shrinkr-edge.zip` from the newest GitHub Release.
2. Open https://partner.microsoft.com/dashboard/microsoftedge/overview and sign in with a Microsoft account. Register as a developer (individual, free).
3. Click "Create new extension" and upload `shrinkr-edge.zip`.
4. Availability: "Public", all markets.
5. Properties: category "Productivity", privacy: no personal data collected, homepage and support URL from this file.
6. Store listings, English: paste the description. Add the 128 px icon (`icons/icon-128.png` from the ZIP) and the screenshots from the README (the form shows the sizes it accepts).
7. Click "Publish". The review can take up to 7 working days.

## Before each new version

1. Raise `version` in `web/manifests/base.json` and `package.json`.
2. Merge, then tag: `git tag v0.2.0 && git push origin v0.2.0`. The Release workflow attaches the ZIPs.
3. Upload the new ZIPs in each dashboard ("Upload new version" / "Update").
