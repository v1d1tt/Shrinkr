// Media type from a file's first bytes, never from its name.

export type MediaKind = "wav" | "flac" | "mp4-video" | "mp4-audio" | "other";

const ascii = (b: Uint8Array, at: number, n: number) => String.fromCharCode(...b.subarray(at, at + n));

// `head`: at least the first 12 bytes. For MP4 the brand only hints; the
// tracks decide later (an "isom" file can hold only audio).
export function sniffMedia(head: Uint8Array): MediaKind {
  if (head.length >= 12 && ascii(head, 0, 4) === "RIFF" && ascii(head, 8, 4) === "WAVE") return "wav";
  if (head.length >= 4 && ascii(head, 0, 4) === "fLaC") return "flac";
  if (head.length >= 12 && ascii(head, 4, 4) === "ftyp") {
    const brand = ascii(head, 8, 4);
    return brand === "M4A " || brand === "M4B " ? "mp4-audio" : "mp4-video";
  }
  return "other";
}
