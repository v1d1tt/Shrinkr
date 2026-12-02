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
  _sh_gunzip(ptr: number, len: number, maxOutput: number): number;
  _sh_gzip_max(ptr: number, len: number): number;
  _sh_shr(ptr: number, len: number): number;
  _sh_unshr(ptr: number, len: number, maxOutput: number): number;
  _sh_result_ok(result: number): number;
  _sh_result_ptr(result: number): number;
  _sh_result_len(result: number): number;
  _sh_result_error(result: number): number;
  _sh_result_free(result: number): void;
  _sh_crc32(ptr: number, len: number): number;
  _sh_crc32_bytewise(ptr: number, len: number): number;
}

export type ShrinkrFactory = (options?: object) => Promise<ShrinkrModule>;
