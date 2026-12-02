# Glossary

Terms as Shrinkr uses them.

| Term | Meaning |
|---|---|
| Lossless | Decompression gives back the exact input bytes. Checked with SHA-256. |
| Lossy | Some detail is removed for a smaller file. Checked with SSIM and PSNR. |
| Core | The C++ library in `core/`. It holds every algorithm. |
| Page | The Shrinkr extension page, written in TypeScript. It runs in the popup or, for long jobs, in a full tab. |
| Worker | The background thread that loads the wasm module and runs the core, so the page stays responsive. |
| Build | One browser's output folder in `dist/` (chrome, edge, firefox, safari). |
| Fast mode | DEFLATE with hash chains and lazy matching. |
| Max mode | DEFLATE with the binary-tree match finder, optimal parsing and block splitting. |
| `.shr` | Shrinkr's own file format for the BWT + rANS method. |
| Verify | Decompress a file with our own decoder and compare it with the original. |
| Target | A size or quality goal for lossy modes, reached by binary search. |
| Round trip | Compress and then decompress; the result must equal the input. |
| Differential test | Check our output with another trusted tool (for example `gunzip` or `flac -t`). |
| Stored block | A DEFLATE block that holds bytes without compression (block type 00, at most 65 535 bytes). Slice 1 writes only these. |
| Feature flag | A per-browser switch in `web/flags/<browser>.json`, written into that browser's build. Used only after a feature was tried in that browser and failed. |
| Match | A repeat of earlier bytes, written as (length 3-258, distance 1-32 768) instead of the bytes. |
| Hash chain | For each 3-byte prefix, a linked list of earlier positions with that prefix; the match finder walks it. |
| Lazy matching | Before taking a match at position i, look at i + 1; if the match there is longer, write a literal and take that one. |
| Block type | A DEFLATE block is stored (00), fixed Huffman (01) or dynamic Huffman (10). The encoder writes the smallest. |
| Check after compress | The automatic Verify of each new `.gz` against the file it came from, right after compress. |
