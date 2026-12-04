// Target size for video: binary search on the encoder bitrate.
//
// An encoder does not hit the bitrate it is given exactly, and the error
// depends on the content. So each step encodes a short sample of the video
// (a few clips spread over it) at a trial bitrate, measures the real bytes
// per second, and predicts the full size. Size grows with bitrate, so a
// binary search (in log space, the range spans three orders of magnitude)
// finds the highest bitrate whose predicted size fits.

// Encodes the sample at `bitrate` (bits/s); returns the bytes per second of
// video it really produced.
export type MeasureRate = (bitrate: number) => Promise<number>;

export interface SearchResult {
  bitrate: number;
  predictedBytes: number;
  steps: { bitrate: number; bytesPerSecond: number }[];
}

export interface SearchOptions {
  minBitrate?: number;
  maxBitrate?: number;
  steps?: number;
}

export async function searchBitrate(
  measure: MeasureRate,
  budgetBytes: number,
  durationSeconds: number,
  { minBitrate = 50_000, maxBitrate = 40_000_000, steps = 7 }: SearchOptions = {},
): Promise<SearchResult> {
  if (!(budgetBytes > 0) || !(durationSeconds > 0)) throw new Error("The target is too small for this file.");
  const log: SearchResult["steps"] = [];
  const predict = async (bitrate: number) => {
    const bytesPerSecond = await measure(bitrate);
    log.push({ bitrate, bytesPerSecond });
    return bytesPerSecond * durationSeconds;
  };

  // Start from the bitrate the budget allows on paper; it narrows the range.
  let lo = Math.log(minBitrate);
  let hi = Math.log(maxBitrate);
  let best = minBitrate;
  let bestBytes = await predict(minBitrate);
  if (bestBytes > budgetBytes) {
    return { bitrate: minBitrate, predictedBytes: bestBytes, steps: log };
  }
  for (let i = 0; i < steps; i++) {
    const mid = Math.exp((lo + hi) / 2);
    const bytes = await predict(mid);
    if (bytes <= budgetBytes) {
      lo = Math.log(mid);
      if (mid > best) {
        best = mid;
        bestBytes = bytes;
      }
    } else {
      hi = Math.log(mid);
    }
  }
  return { bitrate: Math.round(best), predictedBytes: bestBytes, steps: log };
}

// Bytes the moov box needs, roughly: about 20 bytes per sample in the
// tables, plus the fixed boxes. Used to leave room in the budget.
export function containerOverhead(samples: number): number {
  return 4096 + samples * 20;
}

// The "Target" line under a video result: the target, and whether the
// output fits it. The search stops at its lowest bitrate (50 kbit/s), and
// some clips (high frame rate, much motion) are still larger there.
export function targetFact(targetBytes: number, outputBytes: number): string {
  const b = (n: number) => `${n.toLocaleString("en-US")} B`;
  return outputBytes <= targetBytes ? `${b(targetBytes)}, reached` : `${b(targetBytes)}, not reached (output is ${b(outputBytes)})`;
}
