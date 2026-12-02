#pragma once
// FLAC (RFC 9639): WAV reader, encoder and decoder.
//
// Encoder, per block of 4096 samples and per channel:
//   CONSTANT, VERBATIM, FIXED orders 0-4, and LPC orders 1-12
//   (Tukey(0.5) window -> autocorrelation -> Levinson-Durbin -> quantized
//   coefficients); every candidate is costed in bits and the smallest wins.
//   Residuals use partitioned Rice codes with a bottom-up partition search.
//   Stereo: independent, left/side, right/side and mid/side are all costed.
//   STREAMINFO holds the MD5 of the samples (our own MD5).

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "shrinkr/md5.hpp"

namespace shrinkr::flac {

// ---- WAV ------------------------------------------------------------------

struct WavInfo {
    bool ok = false;
    std::string error;
    std::uint32_t sample_rate = 0;
    unsigned channels = 0;
    unsigned bits_per_sample = 0;  // 8, 16 or 24 (integer PCM)
    std::size_t data_offset = 0;   // first byte of the samples in the file
    std::uint64_t data_size = 0;   // bytes of samples (whole frames only)
};

// Reads the RIFF/WAVE header from the start of a file (`file_size` = the
// whole file's size; `head` may be only its first part).
[[nodiscard]] WavInfo parse_wav(std::span<const std::uint8_t> head, std::uint64_t file_size);

// ---- STREAMINFO -------------------------------------------------------------

struct StreamInfo {
    std::uint32_t min_block = 0, max_block = 0;
    std::uint32_t min_frame = 0, max_frame = 0;  // bytes; 0 = unknown
    std::uint32_t sample_rate = 0;
    unsigned channels = 0;
    unsigned bits_per_sample = 0;
    std::uint64_t total_samples = 0;  // per channel; 0 = unknown
    std::array<std::uint8_t, 16> md5{};
};

// "fLaC" + one STREAMINFO metadata block marked last: 42 bytes.
inline constexpr std::size_t kHeaderSize = 42;

// ---- LPC tools (exposed for tests) -------------------------------------------

namespace lpc {
// Tukey window with taper fraction p (0 = rectangle, 1 = Hann).
std::vector<double> tukey(std::size_t n, double p);
// Autocorrelation of x for lags 0..max_lag.
std::vector<double> autocorrelation(std::span<const double> x, unsigned max_lag);
// Levinson-Durbin: for every order m = 1..max_order, the predictor
// x[n] ~ sum_{j=1..m} c[m-1][j-1] * x[n-j]. Stops early if the error hits 0.
std::vector<std::vector<double>> levinson_durbin(std::span<const double> r, unsigned max_order);
// Quantize to `precision`-bit signed integers with a right shift
// (x[n] ~ (sum q_j x[n-j]) >> shift). Returns false if no valid shift exists.
bool quantize(std::span<const double> c, unsigned precision, std::vector<std::int32_t>& q, int& shift);
}  // namespace lpc

// ---- Encoder ---------------------------------------------------------------

struct EncoderOptions {
    unsigned block_size = 4096;
    unsigned max_lpc_order = 12;
    unsigned max_partition_order = 8;
    bool stereo_search = true;  // try left/side, right/side, mid/side
};

struct EncodeStats {
    std::uint64_t frames = 0;
    std::array<std::uint64_t, 4> stereo{};    // independent, left/side, right/side, mid/side
    std::array<std::uint64_t, 4> subframes{}; // constant, verbatim, fixed, lpc
    std::array<std::uint64_t, 33> lpc_order{};
};

class Encoder {
public:
    Encoder(std::uint32_t sample_rate, unsigned channels, unsigned bits_per_sample, EncoderOptions options = {});

    // Little-endian PCM as in a WAV data chunk (8-bit is unsigned), in parts
    // of any size. Appends finished bytes (the header first) to `out`.
    void update_pcm(std::span<const std::uint8_t> pcm, std::vector<std::uint8_t>& out);
    // Interleaved samples (count = frames x channels).
    void update(std::span<const std::int32_t> interleaved, std::vector<std::uint8_t>& out);
    void finish(std::vector<std::uint8_t>& out);

    // The header with the final STREAMINFO (sizes, sample count, MD5). The
    // header written first is a placeholder of the same size; after finish()
    // the caller overwrites the first kHeaderSize bytes with this.
    [[nodiscard]] std::array<std::uint8_t, kHeaderSize> header() const;
    [[nodiscard]] const StreamInfo& info() const noexcept { return info_; }
    [[nodiscard]] const EncodeStats& stats() const noexcept { return stats_; }

private:
    void encode_frame(std::size_t n, std::vector<std::uint8_t>& out);

    EncoderOptions opt_;
    StreamInfo info_;
    EncodeStats stats_;
    Md5 md5_;
    std::vector<std::vector<std::int32_t>> block_;  // per channel
    std::vector<std::uint8_t> carry_;               // partial PCM sample frame
    std::uint64_t frame_number_ = 0;
    bool header_written_ = false;
    bool finished_ = false;
};

// One-shot helpers.
[[nodiscard]] std::vector<std::uint8_t> encode_wav(std::span<const std::uint8_t> wav, EncoderOptions options = {});

// ---- Decoder ---------------------------------------------------------------

struct DecodeResult {
    bool ok = false;
    std::string error;
    StreamInfo info;
    // Samples as little-endian signed integers of ceil(bits/8) bytes,
    // interleaved: exactly the bytes FLAC's MD5 is computed over.
    std::vector<std::uint8_t> pcm;
    bool md5_checked = false;  // false if STREAMINFO's MD5 is all zero
    bool md5_match = false;
};

// Decodes a whole FLAC file. Stops with an error once the PCM would pass
// `max_pcm_bytes` (a guard against huge sample counts in damaged files).
[[nodiscard]] DecodeResult decode(std::span<const std::uint8_t> file, std::size_t max_pcm_bytes);

// The bytes FLAC's MD5 covers, for WAV data-chunk PCM (8-bit unsigned ->
// signed; 16 and 24 bits unchanged).
[[nodiscard]] std::vector<std::uint8_t> wav_pcm_to_md5_bytes(std::span<const std::uint8_t> pcm, unsigned bits);

}  // namespace shrinkr::flac
