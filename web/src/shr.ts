import type { ShrinkrModule } from "./shrinkr-module.ts";
import { type BytesResult, bytesOrThrow, runResult } from "./result.ts";

// .shr: Shrinkr's own format (BWT + move-to-front + zero runs + rANS), in C++.
export const SHR_MAGIC = [0x89, 0x53, 0x48, 0x52]; // 89 'S' 'H' 'R'

export function isShr(bytes: Uint8Array): boolean {
  return SHR_MAGIC.every((b, i) => bytes[i] === b);
}

export function shrWithModule(mod: ShrinkrModule, input: Uint8Array): Uint8Array {
  return bytesOrThrow(runResult(mod, input, (p, n) => mod._sh_shr(p, n)));
}

export function unshrWithModule(mod: ShrinkrModule, shr: Uint8Array, maxOutput: number): BytesResult {
  return runResult(mod, shr, (p, n) => mod._sh_unshr(p, n, maxOutput));
}
