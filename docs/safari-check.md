# Safari check list

Run this by hand on a Mac before each release. Safari has no CI runner for extensions, so this list is the Safari test.

Write the date, the macOS version and the Safari version at the end.

## Set up

1. Download `shrinkr-safari.zip` from the release (or run `npm run build` and use `dist/safari`). Unzip it.
2. Safari > Settings > Advanced: turn on "Show features for web developers".
3. Safari > Settings > Developer: click "Add Temporary Extension" and pick the unzipped folder.
4. Safari > Settings > Extensions: turn on Shrinkr. Safari removes it when Safari quits.

## Checks

Mark each line pass or fail.

| # | Step | Expected result | Pass? |
|---|---|---|---|
| 1 | Click the Shrinkr icon in the toolbar | The page opens in a new tab (no popup in Safari) | |
| 2 | Compress tab, fast mode: drop a text file of about 100 KB | Two results: `.gz` and `.shr`, each with size, ratio, time and MATCH | |
| 3 | Download the `.gz` | Safari asks once to allow downloads from the extension; the file saves | |
| 4 | In Terminal: `gunzip -t <file>.gz` | No output, exit code 0 | |
| 5 | Compress tab, max mode: the same file | Smaller or equal `.gz`; MATCH on both | |
| 6 | Verify tab: the `.gz` from step 3 and the original | MATCH | |
| 7 | Verify tab: the `.shr` and the original | MATCH | |
| 8 | Verify tab: a `.gz` and a different original | MISMATCH, no crash | |
| 9 | Image tab: a PNG, lossless | MATCH; the result is not larger than the input | |
| 10 | Image tab: a JPEG target of at most 100 000 bytes | Result at most 100 000 bytes; SSIM and PSNR shown | |
| 11 | Media tab: a WAV to FLAC | MATCH; the player plays the audio | |
| 12 | Media tab: an MP4, fast start | The player plays the video | |
| 13 | Media tab: an MP4, re-encode to a target size | The job ends (no endless wait); the size is near the target; the video plays | |
| 14 | Open `codec-probe.html` from the extension page link | H.264 and AAC rows filled in | |
| 15 | Close the tab during a max-mode job | No error dialog; the next job works | |
| 16 | Safari > Develop > Web Extension Background Content > Shrinkr: open the console | No red errors during steps 1-15 | |

## Result

- Date:
- macOS version:
- Safari version:
- Release tag or commit:
- All pass? If not, write the step number and what happened.

## Last run

- Date: 2026-12-06
- macOS version: 27.0.1
- Safari version: 27.0.1 (22625.1.29.11.28)
- Release tag or commit: b8e354d (PR #24, with the `.zip` output)
- All pass: yes, steps 1-16, plus several files into one `.zip`.
