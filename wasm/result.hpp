// The one result handle that every wasm function returns to JavaScript
// (web/src/wasm-result.ts reads it): an ok flag, output bytes, an error
// text, a text (JSON or a note) and up to 8 numbers. JavaScript reads it
// with the sh_res_* functions (result.cpp) and frees it with sh_res_free.
#pragma once

#include <array>
#include <cstdint>
#include <exception>
#include <new>
#include <string>
#include <vector>

namespace shrinkr::wasm {

struct Result {
    bool ok = false;
    std::vector<std::uint8_t> data;
    std::string error;
    std::string text;
    std::array<double, 8> num{};
};

// Mark `r` as failed with `what` and return it.
inline Result* fail(Result* r, const char* what) {
    r->ok = false;
    r->error = what;
    r->data.clear();
    return r;
}

// Run `fn` into a new result; any exception becomes an error result.
// Returns nullptr only when the result itself cannot be allocated.
template <typename Fn>
Result* run(Fn fn) {
    auto* r = new (std::nothrow) Result();
    if (!r) return nullptr;
    try {
        fn(*r);
    } catch (const std::bad_alloc&) {  // wasm memory ran out
        fail(r, "out of memory");
    } catch (const std::exception& e) {
        fail(r, e.what());
    } catch (...) {
        fail(r, "internal error");
    }
    return r;
}

}  // namespace shrinkr::wasm
