// Readers for the result handle (result.hpp), shared by every binding.
#include "result.hpp"

#include <emscripten/emscripten.h>

#include <cstddef>

using shrinkr::wasm::Result;

extern "C" {

EMSCRIPTEN_KEEPALIVE int sh_res_ok(Result* r) { return r->ok ? 1 : 0; }
EMSCRIPTEN_KEEPALIVE const std::uint8_t* sh_res_ptr(Result* r) { return r->data.data(); }
EMSCRIPTEN_KEEPALIVE std::size_t sh_res_len(Result* r) { return r->data.size(); }
EMSCRIPTEN_KEEPALIVE const char* sh_res_error(Result* r) { return r->error.c_str(); }
EMSCRIPTEN_KEEPALIVE const char* sh_res_text(Result* r) { return r->text.c_str(); }
EMSCRIPTEN_KEEPALIVE double sh_res_num(Result* r, unsigned i) { return i < r->num.size() ? r->num[i] : 0; }
EMSCRIPTEN_KEEPALIVE void sh_res_free(Result* r) { delete r; }

}  // extern "C"
