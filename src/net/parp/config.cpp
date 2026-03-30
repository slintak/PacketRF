#include "net/parp/config.hpp"

namespace prf::net::parp {

namespace {

bool decode_mode(const std::string& raw, ParpMode* const out) {
    if (out == nullptr) {
        return false;
    }
    if (raw == "standard") {
        *out = ParpMode::Standard;
        return true;
    }
    if (raw == "disabled") {
        *out = ParpMode::Standard;
        return true;
    }
    if (raw == "proxy") {
        *out = ParpMode::Proxy;
        return true;
    }
    return false;
}

bool decode_match(const std::string& raw, ParpMatch* const out) {
    if (out == nullptr) {
        return false;
    }
    if (raw == "in-range") {
        *out = ParpMatch::InRange;
        return true;
    }
    if (raw == "out-of-range") {
        *out = ParpMatch::OutOfRange;
        return true;
    }
    return false;
}

}  // namespace

std::optional<ParpConfig> parse_parp_config(const cfg::EthConfigSection& section) {
    if (!section.valid()) {
        return std::nullopt;
    }
    ParpConfig out{};
    if (!decode_mode(section.get<cfg::EthParpMode>(), &out.mode) ||
        !decode_match(section.get<cfg::EthParpMatch>(), &out.match)) {
        return std::nullopt;
    }
    out.pool = section.get<cfg::EthParpPool>();
    out.target_interface = section.get<cfg::EthParpTargetInterface>();
    return out;
}

std::optional<ParpConfig> parse_parp_config(const cfg::UsbConfigSection& section) {
    if (!section.valid()) {
        return std::nullopt;
    }
    ParpConfig out{};
    if (!decode_mode(section.get<cfg::UsbParpMode>(), &out.mode) ||
        !decode_match(section.get<cfg::UsbParpMatch>(), &out.match)) {
        return std::nullopt;
    }
    out.pool = section.get<cfg::UsbParpPool>();
    out.target_interface = section.get<cfg::UsbParpTargetInterface>();
    return out;
}

}  // namespace prf::net::parp
