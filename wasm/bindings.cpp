// C interface between the worker (JavaScript) and the core (C++).
//
// Compress: the worker owns one handle per job: it copies a part of the
// file into wasm memory, calls sh_gzip_update, reads the output bytes,
// clears them, and repeats. Memory stays at about one part plus one chunk.
//
// Verify: sh_gunzip decodes a whole .gz with our inflate and returns a
// result handle (ok flag, bytes or error text).
//
// Max mode and .shr: sh_gzip_max, sh_shr and sh_unshr work on the whole
// file at once and return the same kind of result handle.
#include <cstddef>
#include <cstdint>
#include <new>
#include <vector>

#include "shrinkr/crc32.hpp"
#include "shrinkr/deflate_max.hpp"
#include "shrinkr/gzip.hpp"
#include "shrinkr/inflate.hpp"
#include "shrinkr/shr.hpp"

namespace {
struct Job {
    shrinkr::GzipWriter writer;
    std::vector<std::uint8_t> out;
};

// Run `fn` into a new result handle; any exception becomes an error result.
template <typename Fn>
void* run(Fn fn) {
    auto* r = new (std::nothrow) shrinkr::InflateResult();
    if (!r) return nullptr;
    try {
        fn(*r);
    } catch (const std::bad_alloc&) {  // wasm memory ran out
        r->ok = false;
        r->error = "out of memory";
        r->data.clear();
    } catch (...) {
        r->ok = false;
        r->error = "internal error";
        r->data.clear();
    }
    return r;
}
}  // namespace

extern "C" {

void* sh_gzip_create() { return new (std::nothrow) Job(); }

// Returns 0 on success, 1 on error.
int sh_gzip_update(void* h, const std::uint8_t* data, std::size_t len) {
    try {
        static_cast<Job*>(h)->writer.update({data, len}, static_cast<Job*>(h)->out);
        return 0;
    } catch (...) {
        return 1;
    }
}

int sh_gzip_finish(void* h) {
    try {
        static_cast<Job*>(h)->writer.finish(static_cast<Job*>(h)->out);
        return 0;
    } catch (...) {
        return 1;
    }
}

const std::uint8_t* sh_gzip_out_ptr(void* h) { return static_cast<Job*>(h)->out.data(); }
std::size_t sh_gzip_out_len(void* h) { return static_cast<Job*>(h)->out.size(); }
void sh_gzip_out_clear(void* h) { static_cast<Job*>(h)->out.clear(); }
std::uint32_t sh_gzip_crc(void* h) { return static_cast<Job*>(h)->writer.crc(); }
void sh_gzip_destroy(void* h) { delete static_cast<Job*>(h); }

void* sh_gunzip(const std::uint8_t* data, std::size_t len, std::size_t max_output) {
    return run([&](shrinkr::InflateResult& r) { r = shrinkr::gunzip({data, len}, max_output); });
}

void* sh_gzip_max(const std::uint8_t* data, std::size_t len) {
    return run([&](shrinkr::InflateResult& r) {
        r.data = shrinkr::gzip_compress_max({data, len});
        r.ok = true;
    });
}

void* sh_shr(const std::uint8_t* data, std::size_t len) {
    return run([&](shrinkr::InflateResult& r) {
        r.data = shrinkr::shr_compress({data, len});
        r.ok = true;
    });
}

void* sh_unshr(const std::uint8_t* data, std::size_t len, std::size_t max_output) {
    return run([&](shrinkr::InflateResult& r) { r = shrinkr::shr_decompress({data, len}, max_output); });
}
int sh_result_ok(void* r) { return static_cast<shrinkr::InflateResult*>(r)->ok ? 1 : 0; }
const std::uint8_t* sh_result_ptr(void* r) { return static_cast<shrinkr::InflateResult*>(r)->data.data(); }
std::size_t sh_result_len(void* r) { return static_cast<shrinkr::InflateResult*>(r)->data.size(); }
const char* sh_result_error(void* r) { return static_cast<shrinkr::InflateResult*>(r)->error.c_str(); }
void sh_result_free(void* r) { delete static_cast<shrinkr::InflateResult*>(r); }

// For the CRC benchmark (scripts/crc-bench.mjs).
std::uint32_t sh_crc32(const std::uint8_t* data, std::size_t len) { return shrinkr::crc32({data, len}); }
std::uint32_t sh_crc32_bytewise(const std::uint8_t* data, std::size_t len) {
    return shrinkr::crc32_bytewise({data, len});
}

}  // extern "C"
