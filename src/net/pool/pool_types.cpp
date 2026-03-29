#include "net/pool/pool_types.hpp"

namespace prf::net::pool {

namespace {

bool ip_in_effective_range(const PoolSnapshot& snapshot, const uint32_t ip) {
    if (!snapshot.valid || snapshot.ip_size == 0u) {
        return false;
    }
    const uint64_t start = static_cast<uint64_t>(snapshot.ip_start);
    const uint64_t end_exclusive = start + static_cast<uint64_t>(snapshot.ip_size);
    const uint64_t value = static_cast<uint64_t>(ip);
    return value >= start && value < end_exclusive;
}

bool ip_in_effective_subnet(const PoolSnapshot& snapshot, const uint32_t ip) {
    if (!snapshot.valid || snapshot.subnet_mask == 0u) {
        return false;
    }
    return (ip & snapshot.subnet_mask) == (snapshot.ip_start & snapshot.subnet_mask);
}

}  // namespace

PoolIpClass classify_ip_against_pool(const PoolSnapshot& snapshot, const uint32_t ip) {
    if (!snapshot.valid) {
        return PoolIpClass::OutsideSubnet;
    }
    if (ip_in_effective_range(snapshot, ip)) {
        return PoolIpClass::InRange;
    }
    if (ip_in_effective_subnet(snapshot, ip)) {
        return PoolIpClass::InSubnetOutOfRange;
    }
    return PoolIpClass::OutsideSubnet;
}

}  // namespace prf::net::pool
