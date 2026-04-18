#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "pr/afsk/decoder.hpp"

namespace prf::pr::tests::vector_utils {

inline std::string read_text_file(const std::filesystem::path& path) {
    std::ifstream in(path);
    if (!in) {
        throw std::runtime_error("cannot open text file: " + path.string());
    }
    std::stringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

inline std::string json_string(const std::string& json, const std::string& key) {
    const std::string token = "\"" + key + "\"";
    const std::size_t key_pos = json.find(token);
    if (key_pos == std::string::npos) {
        throw std::runtime_error("missing JSON key: " + key);
    }
    const std::size_t colon_pos = json.find(':', key_pos + token.size());
    const std::size_t quote_begin = json.find('"', colon_pos + 1U);
    const std::size_t quote_end = json.find('"', quote_begin + 1U);
    if (colon_pos == std::string::npos || quote_begin == std::string::npos || quote_end == std::string::npos) {
        throw std::runtime_error("invalid JSON string field: " + key);
    }
    return json.substr(quote_begin + 1U, quote_end - quote_begin - 1U);
}

inline std::vector<std::uint8_t> from_hex(const std::string& hex) {
    if ((hex.size() % 2U) != 0U) {
        throw std::runtime_error("hex string must have even length");
    }

    auto nibble = [](const char c) -> std::uint8_t {
        if (c >= '0' && c <= '9') {
            return static_cast<std::uint8_t>(c - '0');
        }
        if (c >= 'a' && c <= 'f') {
            return static_cast<std::uint8_t>(10 + c - 'a');
        }
        if (c >= 'A' && c <= 'F') {
            return static_cast<std::uint8_t>(10 + c - 'A');
        }
        throw std::runtime_error("invalid hex digit");
    };

    std::vector<std::uint8_t> out;
    out.reserve(hex.size() / 2U);
    for (std::size_t i = 0U; i < hex.size(); i += 2U) {
        out.push_back(static_cast<std::uint8_t>((nibble(hex[i]) << 4U) | nibble(hex[i + 1U])));
    }
    return out;
}

inline std::vector<bool> drain_bits(prf::pr::Afsk1200Decoder& decoder) {
    std::vector<bool> out;
    bool bit = false;
    while (decoder.pop_bit(&bit)) {
        out.push_back(bit);
    }
    return out;
}

inline std::vector<bool> invert_bits(const std::vector<bool>& bits) {
    std::vector<bool> out;
    out.reserve(bits.size());
    for (const bool bit : bits) {
        out.push_back(!bit);
    }
    return out;
}

inline std::vector<bool> nrzi_decode(const std::vector<bool>& levels, const bool initial_level) {
    std::vector<bool> out;
    out.reserve(levels.size());
    bool previous = initial_level;
    for (const bool level : levels) {
        out.push_back(level == previous);
        previous = level;
    }
    return out;
}

inline bool try_extract_matching_frame(
    const std::vector<bool>& raw_levels,
    const std::vector<std::uint8_t>& expected_frame_no_fcs) {
    constexpr std::array<bool, 8U> kFlag = {false, true, true, true, true, true, true, false};

    for (const bool invert : {false, true}) {
        const std::vector<bool> levels = invert ? invert_bits(raw_levels) : raw_levels;
        for (const bool decode_nrzi : {true, false}) {
            for (const bool initial_level : {false, true}) {
                const std::vector<bool> bits = decode_nrzi ? nrzi_decode(levels, initial_level) : levels;
                if (!decode_nrzi && initial_level) {
                    continue;
                }

                std::size_t i = 0U;
                while (i + kFlag.size() <= bits.size()) {
                    bool flag_found = true;
                    for (std::size_t j = 0U; j < kFlag.size(); ++j) {
                        if (bits[i + j] != kFlag[j]) {
                            flag_found = false;
                            break;
                        }
                    }
                    if (!flag_found) {
                        ++i;
                        continue;
                    }

                    std::size_t cursor = i + kFlag.size();
                    std::vector<bool> frame_bits;
                    std::size_t one_count = 0U;

                    while (cursor < bits.size()) {
                        if (cursor + kFlag.size() <= bits.size()) {
                            bool end_flag = true;
                            for (std::size_t j = 0U; j < kFlag.size(); ++j) {
                                if (bits[cursor + j] != kFlag[j]) {
                                    end_flag = false;
                                    break;
                                }
                            }
                            if (end_flag) {
                                if ((frame_bits.size() % 8U) == 0U && frame_bits.size() >= 16U) {
                                    std::vector<std::uint8_t> frame_bytes;
                                    frame_bytes.reserve(frame_bits.size() / 8U);
                                    for (std::size_t bit_i = 0U; bit_i < frame_bits.size(); bit_i += 8U) {
                                        std::uint8_t byte = 0U;
                                        for (std::size_t bit_j = 0U; bit_j < 8U; ++bit_j) {
                                            if (frame_bits[bit_i + bit_j]) {
                                                byte = static_cast<std::uint8_t>(byte | (1U << bit_j));
                                            }
                                        }
                                        frame_bytes.push_back(byte);
                                    }

                                    if (frame_bytes.size() >= 2U) {
                                        frame_bytes.resize(frame_bytes.size() - 2U);
                                    }
                                    if (frame_bytes == expected_frame_no_fcs) {
                                        return true;
                                    }
                                }
                                i = cursor + kFlag.size();
                                break;
                            }
                        }

                        const bool bit = bits[cursor];
                        ++cursor;
                        if (bit) {
                            ++one_count;
                            frame_bits.push_back(true);
                            if (one_count > 6U) {
                                i = cursor;
                                break;
                            }
                        } else {
                            if (one_count == 5U) {
                                one_count = 0U;
                                continue;
                            }
                            one_count = 0U;
                            frame_bits.push_back(false);
                        }
                    }

                    if (cursor >= bits.size()) {
                        i = bits.size();
                    }
                }
            }
        }
    }
    return false;
}

}  // namespace prf::pr::tests::vector_utils
