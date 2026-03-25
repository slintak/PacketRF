#include "net/routing_config.hpp"

#include <string>

namespace prf::net::cfg::validators {

namespace {

bool is_valid_iface_char(const char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
}

}  // namespace

bool default_interface(prf::config::ConfigValue* const value) {
    if (value == nullptr) {
        return false;
    }
    std::string raw{};
    if (!value->as_string(&raw)) {
        return false;
    }
    if (raw == "none" || raw == "auto") {
        return true;
    }
    if (raw.empty() || raw.size() > 15u) {
        return false;
    }
    for (const char ch : raw) {
        if (!is_valid_iface_char(ch)) {
            return false;
        }
    }
    return true;
}

}  // namespace prf::net::cfg::validators
