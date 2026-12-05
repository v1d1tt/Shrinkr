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
  _sh_zip_create(maxMode: number): number;
  _sh_zip_add(handle: number, name: number, nameLen: number, ptr: number, len: number, dosTime: number): number;
  _sh_zip_finish(handle: number): number;
  _sh_zip_destroy(handle: number): void;
  _sh_unzip(ptr: number, len: number, maxOutput: number): number;
  // The result handle (wasm/result.hpp); read it with wasm-result.ts.
  _sh_res_ok(r: number): number;
  _sh_res_ptr(r: number): number;
  _sh_res_len(r: number): number;
  _sh_res_error(r: number): number;
  _sh_res_text(r: number): number;
  _sh_res_num(r: number, i: number): number;
  _sh_res_free(r: number): void;
  _sh_crc32(ptr: number, len: number): number;
  _sh_crc32_bytewise(ptr: number, len: number): number;
}

export type ShrinkrFactory = (options?: object) => Promise<ShrinkrModule>;
