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
| ZIP | An archive of one or more files (PKWARE APPNOTE 6.3). Each file has a local header and its data, stored (method 0) or DEFLATE (method 8); a central directory at the end lists every file. Shrinkr writes and reads it with its own C++ code, without ZIP64, so each file and the whole archive stay under 4 GiB. |
| Store fallback | A ZIP entry is written stored (method 0) when DEFLATE would make it larger, as with already-compressed data. |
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
| FLAC | Free Lossless Audio Codec (RFC 9639). Shrinkr writes and reads it with its own C++ code. |
| Block (audio) | 4 096 samples per channel that the FLAC encoder codes together as one frame. |
| Subframe | One channel of a FLAC frame, coded as constant, verbatim, fixed predictor or LPC, whichever is smallest. |
| LPC | Linear prediction: each sample is predicted from the previous 1-12 samples with quantized coefficients; only the error (the residual) is stored. |
| Levinson-Durbin | The O(p²) recursion that finds the LPC coefficients for every order 1..p from the autocorrelation, without solving each system from scratch. |
| Tukey window | A window that is flat in the middle and fades to zero at both ends; applied before autocorrelation so the block edges do not distort the prediction. |
| Rice code | A code for a residual: the high bits in unary, the low k bits as they are. FLAC chooses k per partition. |
| Partition order | A block's residuals are split into 2^order equal parts, each with its own Rice parameter. The encoder picks the order bottom-up by merging the costs of child parts. |
| Stereo mode | How a FLAC frame codes two channels: left/right, left/side, right/side or mid/side (side = left - right). The encoder costs all four. |
| STREAMINFO | The FLAC header block: sizes, sample rate, channels, bits, sample count and the MD5 of the audio. |
| Box | The unit of an MP4 file: a size, a four-letter type and a body, which can hold more boxes. |
| moov / mdat | The MP4 box with the description of every track (moov) and the box with the coded audio and video (mdat). |
| Sample table | Per track, for every sample (a video frame or an audio frame): offset in the file, size, decode time, presentation time, key frame or not. Built from the stts, ctts, stss, stsz, stsc and stco/co64 boxes. |
| Sample entry | The box in stsd that names a track's codec and holds its setup bytes (avcC for H.264, esds for AAC, dOps for Opus). |
| Fast start | An MP4 with moov before mdat, so a player can start before the whole file has arrived. |
| Remux | Write the same samples into a new container, with no re-encode. Shrinkr's lossless MP4 mode is a fast-start remux. |
| Edit list | An MP4 box (elst) that says which part of a track's media time to show; used to hide the delay that B-frames add. |
| WebCodecs | The browser API for the browser's own audio and video encoders and decoders (VideoEncoder, AudioEncoder and their decoders). |
| Encoder self-test | A short real encode (8 frames, 3 s limit) that Shrinkr runs before trusting an H.264 setting, because a browser can report a setting as supported and then hang. |
| Codec check | `codec-probe.html`: a page that encodes and decodes with each codec in the page and in a worker and prints the result; linked from the media tab. |
| Colour type | How a PNG stores a pixel: gray (0), RGB (2), palette (3), gray + alpha (4) or RGBA (6). |
| Bit depth | Bits per sample in a PNG: 1, 2, 4, 8 or 16. |
| Palette | A table of at most 256 colours; each pixel stores only its index (PNG colour type 3, chunk `PLTE`). |
| Key colour | One colour that a PNG `tRNS` chunk marks as fully transparent, so the image needs no alpha channel. |
| Lossless reduction | A smaller way to store the same pixels: drop an alpha that is always 255, gray instead of RGB, a palette, a smaller bit depth, a key colour. |
| Row filter | A PNG predictor applied per row before DEFLATE: None, Sub, Up, Average or Paeth. Each row says which one it used. |
| Filter strategy | How the filter of each row is chosen: one type for all rows, minimum sum, minimum entropy or brute force. The writer tries all and keeps the smallest. |
| Adam7 | PNG interlacing: the pixels come in 7 passes, each a coarser grid, so a partial file shows a rough image. |
| Quantization (palette) | Reducing an image to k colours for a lossy PNG. |
| Median cut | The first palette: split the colour box with the largest error at the weighted median of its widest channel, until there are k boxes. |
| k-means | Refining the palette: move every colour to its nearest entry, every entry to the mean of its colours, repeat. |
| k-d tree | A binary tree that splits points on one axis per level; finds the nearest palette colour in O(log k) on average. |
| Dithering | Spreading each pixel's rounding error to its neighbours (Floyd-Steinberg: 7/16, 3/16, 5/16, 1/16), so a few colours look like more. |
| YCbCr | Luma (Y) and two colour-difference channels (Cb, Cr); JPEG codes these instead of R, G and B. |
| Chroma subsampling (4:2:0) | Cb and Cr at half the width and height: the eye sees less colour detail than brightness detail. |
| MCU | Minimum coded unit: in 4:2:0 JPEG, a 16 x 16 pixel area, coded as 4 luma blocks, 1 Cb block and 1 Cr block. |
| DCT | Discrete cosine transform: turns an 8 x 8 block into 64 frequency coefficients. AAN is a fast way to compute it (5 multiplications per 8 samples, the rest folded into the quantization). |
| Quantization table | 64 step sizes, one per DCT coefficient; a coefficient is stored as round(c / step). The quality setting scales the table. |
| Zigzag order | The order of the 64 coefficients in the file, from low to high frequency, so the zeros at the end form one run. |
| Trellis quantization | Choosing each coefficient's level (0, or one of the two nearest) by dynamic programming, to minimise distortion + lambda * bits instead of rounding. |
| Optimized Huffman table | A JPEG Huffman table built from the symbol counts of this image (package-merge, at most 16 bits), not the example table of the standard. |
| SSIM | Structural similarity (0 to 1): compares local means, contrast and structure, close to what people see. 1 = identical. |
| PSNR | Peak signal-to-noise ratio in dB, from the mean squared error. Higher = closer; "exact" for identical images. |
| Fancy upsampling | Rebuilding full-size chroma from 4:2:0 with a 9/16, 3/16, 3/16, 1/16 weighting of the four nearest samples (libjpeg's default). |
| Reference decoder | A trusted decoder from another project (libpng, libjpeg-turbo, the browser) that our files must open in. |
| Job state | The state of one job on a panel: empty, ready, running, done or failed (`web/src/job-state.ts`). A worker reply counts only while its job is running. |
| Result handle | What every wasm function returns to the page (`wasm/result.hpp`): ok flag, bytes, error text, a text and 8 numbers. `web/src/wasm-result.ts` reads it and frees it. |
| Release ZIP | One browser's build folder zipped for a GitHub Release (`shrinkr-<browser>.zip`), with `manifest.json` at the top. |
| Source ZIP | The committed source at the release tag (`shrinkr-source.zip`), for store reviewers who rebuild the extension. |
