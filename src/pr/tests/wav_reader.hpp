#pragma once

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace prf::pr::tests {

struct WavPcm16Mono final {
    std::uint32_t sample_rate_hz{0U};
    std::vector<std::int16_t> samples{};
};

inline std::uint16_t read_u16_le(std::istream& in) {
    std::uint8_t raw[2]{};
    in.read(reinterpret_cast<char*>(raw), sizeof(raw));
    return static_cast<std::uint16_t>(raw[0] | (static_cast<std::uint16_t>(raw[1]) << 8U));
}

inline std::uint32_t read_u32_le(std::istream& in) {
    std::uint8_t raw[4]{};
    in.read(reinterpret_cast<char*>(raw), sizeof(raw));
    return static_cast<std::uint32_t>(
        raw[0] |
        (static_cast<std::uint32_t>(raw[1]) << 8U) |
        (static_cast<std::uint32_t>(raw[2]) << 16U) |
        (static_cast<std::uint32_t>(raw[3]) << 24U));
}

inline WavPcm16Mono read_wav_pcm16_mono(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("cannot open wav file: " + path);
    }

    char riff[4]{};
    in.read(riff, sizeof(riff));
    if (std::string(riff, sizeof(riff)) != "RIFF") {
        throw std::runtime_error("wav is not RIFF: " + path);
    }
    (void)read_u32_le(in);
    char wave[4]{};
    in.read(wave, sizeof(wave));
    if (std::string(wave, sizeof(wave)) != "WAVE") {
        throw std::runtime_error("wav is not WAVE: " + path);
    }

    bool have_fmt = false;
    bool have_data = false;
    std::uint16_t audio_format = 0U;
    std::uint16_t channels = 0U;
    std::uint16_t bits_per_sample = 0U;
    WavPcm16Mono out{};

    while (in && (!have_fmt || !have_data)) {
        char chunk_id[4]{};
        in.read(chunk_id, sizeof(chunk_id));
        if (!in) {
            break;
        }
        const std::uint32_t chunk_size = read_u32_le(in);
        const std::string id(chunk_id, sizeof(chunk_id));

        if (id == "fmt ") {
            audio_format = read_u16_le(in);
            channels = read_u16_le(in);
            out.sample_rate_hz = read_u32_le(in);
            (void)read_u32_le(in);
            (void)read_u16_le(in);
            bits_per_sample = read_u16_le(in);
            if (chunk_size > 16U) {
                in.seekg(static_cast<std::streamoff>(chunk_size - 16U), std::ios::cur);
            }
            have_fmt = true;
            continue;
        }

        if (id == "data") {
            if (chunk_size % sizeof(std::int16_t) != 0U) {
                throw std::runtime_error("wav data chunk has odd pcm16 size: " + path);
            }
            out.samples.resize(chunk_size / sizeof(std::int16_t));
            in.read(reinterpret_cast<char*>(out.samples.data()), static_cast<std::streamsize>(chunk_size));
            have_data = true;
            continue;
        }

        in.seekg(static_cast<std::streamoff>(chunk_size), std::ios::cur);
    }

    if (!have_fmt || !have_data) {
        throw std::runtime_error("wav missing fmt/data chunk: " + path);
    }
    if (audio_format != 1U) {
        throw std::runtime_error("wav is not PCM format 1: " + path);
    }
    if (channels != 1U) {
        throw std::runtime_error("wav is not mono: " + path);
    }
    if (bits_per_sample != 16U) {
        throw std::runtime_error("wav is not 16-bit pcm: " + path);
    }

    return out;
}

}  // namespace prf::pr::tests
