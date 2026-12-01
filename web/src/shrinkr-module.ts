// Types for the Emscripten module (build-wasm/shrinkr.mjs). Only the parts
// the page code uses. Pointers are plain numbers into wasm memory.
export interface ShrinkrModule {
  HEAPU8: Uint8Array;
  _malloc(size: number): number;
  _free(ptr: number): void;
  _sh_gzip_create(): number;
  _sh_gzip_update(handle: number, ptr: number, len: number): number;
  _sh_gzip_finish(handle: number): number;
  _sh_gzip_out_ptr(handle: number): number;
  _sh_gzip_out_len(handle: number): number;
  _sh_gzip_out_clear(handle: number): void;
  _sh_gzip_crc(handle: number): number;
  _sh_gzip_destroy(handle: number): void;
}

export type ShrinkrFactory = (options?: object) => Promise<ShrinkrModule>;
