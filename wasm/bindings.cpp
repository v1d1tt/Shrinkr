// C interface between the worker (JavaScript) and the core (C++).
// The worker owns one handle per job: it copies a part of the file into
// wasm memory, calls sh_gzip_update, reads the output bytes, clears them,
// and repeats. Memory stays at about one part plus one block.
#include <cstddef>
#include <cstdint>
#include <new>
#include <vector>

#include "shrinkr/gzip.hpp"

namespace {
struct Job {
    shrinkr::GzipWriter writer;
    std::vector<std::uint8_t> out;
};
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

}  // extern "C"
