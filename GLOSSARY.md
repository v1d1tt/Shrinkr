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
| Binary-tree match finder | Max mode's match search. Every earlier position in the window is a node of a binary search tree ordered by the bytes that follow it; one walk down the tree inserts the current position and finds its longest matches. |
| Optimal parsing | Choosing literals and matches as the cheapest path through all positions of the input (a shortest path in a DAG), not one match at a time. |
| Cost-model pass | One run of optimal parsing whose bit costs come from the symbol counts of the run before. Max mode does 5 per block. |
| Block splitting | Cutting the input into DEFLATE blocks where two Huffman tables cost less than one. |
| Segment | The 1 MiB part of the input that max mode searches and parses at a time. |
| Suffix array | The start positions of all suffixes of a string, in sorted order. |
| SA-IS | The linear-time suffix array algorithm (induced sorting) that `.shr` uses. |
| BWT | Burrows-Wheeler transform: the last column of the sorted rotations of a block. Similar contexts end up next to each other, so the bytes form runs. |
| Primary index | The row of the BWT where the end marker is; the inverse transform needs it. |
| LF-mapping | The inverse BWT step: from a row, the row of the rotation that starts one byte earlier. |
| Move-to-front | Each byte becomes its place in a list of recent bytes, then moves to the front; runs become zeros. |
| Zero-run coding | A run of zeros written as its length in bijective base 2 with two symbols, RUNA and RUNB (the bzip2 method). |
| rANS | Range asymmetric numeral systems: an entropy coder that spends fractional bits per symbol, like arithmetic coding, at about the speed of Huffman decoding. |
| Selector | In a `.shr` block, the number of the frequency table that a group of 64 symbols uses. |
| Hand-off | The popup stores the picked file in IndexedDB and opens a tab, which takes the file and runs the job (max mode on files over 2 MiB). |
