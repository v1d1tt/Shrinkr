# ADR 0004: The .shr file format

Date: 2026-12-02. Status: accepted.

## Context

Slice 3 adds a second lossless method: Burrows-Wheeler transform, move-to-front, zero-run coding and rANS. No standard container holds rANS-coded BWT data, so Shrinkr needs a file format of its own. A file format is hard to change once files exist: every later version must still read the old ones.

## Options

| Option | For | Against |
|---|---|---|
| bzip2's format | Other tools read it | It fixes Huffman coding with 6 tables of at most 20-bit codes; rANS cannot go in it |
| One stream, no blocks | Smallest header | One bad byte loses the whole file; memory grows with the file (the suffix array needs 4 bytes per input byte) |
| **Own format: magic, version, block size, then blocks with their own CRC-32** | Damage is found per block; memory stays at one block; a version byte lets a newer reader keep reading version 1 | Only Shrinkr reads it (the page's Verify tab and `shrinkr-cli unshr` do) |

## Decision

The layout in `core/include/shrinkr/shr.hpp`:

- Header: `89 'S' 'H' 'R'`, version (1), log2 of the block size (10-24; the writer uses 20, 1 MiB).
- Each block: decoded length, CRC-32 of the decoded bytes, BWT primary index, symbol count, payload length, payload (1-16 frequency tables, the selector table, the rANS stream).
- End: a block length of 0, then the total length as 64 bits.

The first byte is 0x89, outside ASCII, so a text file is never taken for a `.shr` (the PNG trick). The reader checks every field against its limits before it uses it, and the fuzz target `core/fuzz/shr_fuzz.cpp` runs on every PR.

## Consequences

- A reader that sees a version other than 1 stops with "unsupported .shr version N".
- Changing the model (more tables, other group size) needs version 2; the reader must keep the version 1 path.
- Block size up to 16 MiB keeps decoder memory under about 100 MB.
