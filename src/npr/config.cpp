#include "npr/config.hpp"

#include <cstdint>
#include <string>

#include "npr/callsign_codec.hpp"

namespace npr::cfg::validators {

bool role(prf::config::ConfigValue* const value) {
    if (value == nullptr) {
        return false;
    }
    std::string raw{};
    if (!value->as_string(&raw)) {
        return false;
    }
    if (raw == "slave" || raw == "master") {
        return true;
    }
    return false;
}

bool modulation_id(prf::config::ConfigValue* const value) {
    if (value == nullptr) {
        return false;
    }
    uint64_t modulation = 0u;
    if (!value->as_uint64(&modulation)) {
        return false;
    }
    switch (modulation) {
        case 11u:
        case 12u:
        case 13u:
        case 14u:
        case 20u:
        case 21u:
        case 22u:
        case 23u:
        case 24u:
            return true;
        default:
            return false;
    }
}

bool callsign(prf::config::ConfigValue* const value) {
    if (value == nullptr) {
        return false;
    }
    std::string callsign_value{};
    if (!value->as_string(&callsign_value)) {
        return false;
    }
    if (callsign_value.size() > npr::rf::kCallsignSuffixMaxLen) {
        return false;
    }
    for (const char ch : callsign_value) {
        const unsigned char uch = static_cast<unsigned char>(ch);
        if (uch < 0x20u || uch > 0x7Eu) {
            return false;
        }
    }
    return true;
}

bool slave_requested_ip_size(prf::config::ConfigValue* const value) {
    if (value == nullptr) {
        return false;
    }
    uint64_t requested = 0u;
    if (!value->as_uint64(&requested)) {
        return false;
    }
    if (requested < npr::cfg::kMinRequestedIpPoolSize) {
        requested = npr::cfg::kMinRequestedIpPoolSize;
    }
    *value = prf::config::ConfigValue(requested);
    return true;
}

bool master_pool(prf::config::ConfigValue* const value) {
    if (value == nullptr) {
        return false;
    }
    std::string pool_name{};
    if (!value->as_string(&pool_name)) {
        return false;
    }
    if (pool_name.empty()) {
        return false;
    }
    return true;
}

}  // namespace npr::cfg::validators
