// C interface between the worker (JavaScript) and the core (C++).
//
// Compress: the worker owns one handle per job: it copies a part of the
// file into wasm memory, calls sh_gzip_update, reads the output bytes,
// clears them, and repeats. Memory stays at about one part plus one chunk.
//
// Verify: sh_gunzip decodes a whole .gz with our inflate and returns a
// result handle (result.hpp: ok flag, bytes or error text).
//
// Max mode and .shr: sh_gzip_max, sh_shr and sh_unshr work on the whole
// file at once and return the same kind of result handle.
#include <cstddef>
#include <cstdint>
#include <new>
#include <utility>
#include <vector>

#include "result.hpp"

#include "shrinkr/crc32.hpp"
#include "shrinkr/deflate_max.hpp"
#include "shrinkr/gzip.hpp"
#include "shrinkr/inflate.hpp"
#include "shrinkr/shr.hpp"

using shrinkr::wasm::run;

namespace {
struct Job {
    shrinkr::GzipWriter writer;
    std::vector<std::uint8_t> out;
};

// Copy a core result (ok flag, bytes, error) into a result handle.
void take(shrinkr::wasm::Result& r, shrinkr::InflateResult&& x) {
    r.ok = x.ok;
    r.data = std::move(x.data);
    r.error = std::move(x.error);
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
    return run([&](shrinkr::wasm::Result& r) { take(r, shrinkr::gunzip({data, len}, max_output)); });
}

void* sh_gzip_max(const std::uint8_t* data, std::size_t len) {
    return run([&](shrinkr::wasm::Result& r) {
        r.data = shrinkr::gzip_compress_max({data, len});
        r.ok = true;
    });
}

void* sh_shr(const std::uint8_t* data, std::size_t len) {
    return run([&](shrinkr::wasm::Result& r) {
        r.data = shrinkr::shr_compress({data, len});
        r.ok = true;
    });
}

void* sh_unshr(const std::uint8_t* data, std::size_t len, std::size_t max_output) {
    return run([&](shrinkr::wasm::Result& r) { take(r, shrinkr::shr_decompress({data, len}, max_output)); });
}

// For the CRC benchmark (scripts/crc-bench.mjs).
std::uint32_t sh_crc32(const std::uint8_t* data, std::size_t len) { return shrinkr::crc32({data, len}); }
std::uint32_t sh_crc32_bytewise(const std::uint8_t* data, std::size_t len) {
    return shrinkr::crc32_bytewise({data, len});
}

}  // extern "C"
