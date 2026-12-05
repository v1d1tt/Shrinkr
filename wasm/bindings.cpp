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
//
// ZIP: the worker makes one ZipWriter handle (sh_zip_create), adds each
// file whole (sh_zip_add), then takes the archive (sh_zip_finish). sh_unzip
// returns every entry in one byte string: for each, the name length (u32),
// the name (UTF-8), the data length (u32) and the data, little-endian.
#include <cstddef>
#include <cstdint>
#include <new>
#include <string_view>
#include <utility>
#include <vector>

#include "result.hpp"

#include "shrinkr/crc32.hpp"
#include "shrinkr/deflate_max.hpp"
#include "shrinkr/gzip.hpp"
#include "shrinkr/inflate.hpp"
#include "shrinkr/shr.hpp"
#include "shrinkr/zip.hpp"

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

void* sh_zip_create(int max_mode) { return new (std::nothrow) shrinkr::ZipWriter(max_mode != 0); }

void* sh_zip_add(void* h, const char* name, std::size_t name_len, const std::uint8_t* data, std::size_t len,
                 std::uint32_t dos_time) {
    return run([&](shrinkr::wasm::Result& r) {
        static_cast<shrinkr::ZipWriter*>(h)->add(std::string_view(name, name_len), {data, len}, dos_time);
        r.ok = true;
    });
}

void* sh_zip_finish(void* h) {
    return run([&](shrinkr::wasm::Result& r) {
        r.data = static_cast<shrinkr::ZipWriter*>(h)->finish();
        r.ok = true;
    });
}

void sh_zip_destroy(void* h) { delete static_cast<shrinkr::ZipWriter*>(h); }

void* sh_unzip(const std::uint8_t* data, std::size_t len, std::size_t max_output) {
    return run([&](shrinkr::wasm::Result& r) {
        shrinkr::ZipReadResult z = shrinkr::zip_read({data, len}, max_output);
        if (!z.ok) {
            r.error = std::move(z.error);
            return;
        }
        auto put32 = [&](std::size_t v) {
            for (int i = 0; i < 4; ++i) r.data.push_back(static_cast<std::uint8_t>((v >> (8 * i)) & 0xFFu));
        };
        for (const auto& e : z.entries) {
            put32(e.name.size());
            r.data.insert(r.data.end(), e.name.begin(), e.name.end());
            put32(e.data.size());
            r.data.insert(r.data.end(), e.data.begin(), e.data.end());
        }
        r.num[0] = static_cast<double>(z.entries.size());
        r.ok = true;
    });
}

// For the CRC benchmark (scripts/crc-bench.mjs).
std::uint32_t sh_crc32(const std::uint8_t* data, std::size_t len) { return shrinkr::crc32({data, len}); }
std::uint32_t sh_crc32_bytewise(const std::uint8_t* data, std::size_t len) {
    return shrinkr::crc32_bytewise({data, len});
}

}  // extern "C"
