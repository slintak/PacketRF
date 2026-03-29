#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

/// Pool-oriented IPv4 address management types shared by config, runtime, and
/// future allocators such as DHCP or NPR master admission.
///
/// The pool subsystem deliberately exposes a small set of plain value objects:
/// one structure for source snapshots, one for effective pool snapshots, one
/// for client identity, and one for concrete allocations. This keeps the module
/// transport-agnostic and easy to inspect in logs, tests, and Doxygen output.
namespace prf::net::pool {

/// Declares whether a pool is configured from static values or from a live
/// runtime source such as `np2`.
enum class PoolType : uint8_t {
    /// Pool parameters come directly from persistent config.
    Static = 0u,
    /// Pool parameters are published at runtime via `IPoolSourceSink`.
    Dynamic,
};

/// Distinguishes a temporary offered address from a committed lease-like
/// allocation.
enum class PoolAllocationState : uint8_t {
    /// Block is reserved for one client but not yet finalized.
    Offered = 0u,
    /// Block is active and should be reused for the same client when possible.
    Committed,
};

/// Classification of one IPv4 destination against effective pool addressing.
///
/// The class is derived from effective pool snapshot semantics and is consumed
/// by higher-level routing/policy modules such as proxy ARP.
enum class PoolIpClass : uint8_t {
    /// Address is outside effective pool subnet.
    OutsideSubnet = 0u,
    /// Address is inside effective pool subnet but outside effective pool range.
    InSubnetOutOfRange,
    /// Address is inside effective pool range.
    InRange,
};

/// Live network parameters published by a dynamic source owner.
///
/// This is the input shape used by runtime producers such as NPR slave. The
/// pool manager validates and translates it into `PoolSnapshot`.
///
/// Example:
/// @code
/// prf::net::pool::PoolSourceSnapshot src{};
/// src.valid = true;
/// src.source_revision = 7;
/// src.ip_start = 0x0A0A0001u;
/// src.ip_size = 8u;
/// src.subnet_mask = 0xFFFFFF00u;
/// src.interface_ip_valid = true;
/// src.interface_ip = 0x0A0A0002u;
/// @endcode
struct PoolSourceSnapshot final {
    /// `true` when source currently exposes a usable IPv4 range.
    bool valid = false;
    /// Monotonic source-owned revision used to suppress redundant republishes.
    uint32_t source_revision = 0u;
    /// First IPv4 address in source-provided range.
    uint32_t ip_start = 0u;
    /// Number of addresses in the source-provided range.
    uint32_t ip_size = 0u;
    /// Subnet mask associated with the range.
    uint32_t subnet_mask = 0u;
    /// `true` when gateway should be advertised to pool clients.
    bool gateway_active = false;
    /// Optional gateway within the same subnet.
    uint32_t gateway = 0u;
    /// `true` when DNS server should be advertised to pool clients.
    bool dns_active = false;
    /// Optional DNS server within the same subnet.
    uint32_t dns_server = 0u;
    /// `true` when the source interface has its own address inside the range.
    bool interface_ip_valid = false;
    /// Source interface IP reserved for the owning interface, for example `np2`.
    uint32_t interface_ip = 0u;
};

/// Effective pool view visible to clients of the pool manager.
///
/// Unlike `PoolSourceSnapshot`, this structure is already validated and carries
/// a pool-local generation. Clients should treat a generation change as a full
/// invalidation of previous allocations.
struct PoolSnapshot final {
    /// `true` when the pool exists in config and is enabled.
    bool configured = false;
    /// `true` when the pool currently has a valid address range.
    bool valid = false;
    /// Pool-local generation incremented whenever effective parameters change.
    uint32_t generation = 0u;
    /// First IPv4 address in the effective range.
    uint32_t ip_start = 0u;
    /// Number of addresses in the effective range.
    uint32_t ip_size = 0u;
    /// Effective subnet mask.
    uint32_t subnet_mask = 0u;
    /// `true` when gateway is part of the effective parameters.
    bool gateway_active = false;
    /// Effective gateway address.
    uint32_t gateway = 0u;
    /// `true` when DNS server is part of the effective parameters.
    bool dns_active = false;
    /// Effective DNS server address.
    uint32_t dns_server = 0u;
};

/// Stable client identity used as the primary lookup key in pool allocations.
///
/// `client_id` is the canonical identity. `mac` is optional metadata that may
/// be useful for diagnostics or future DHCP integration, but it does not
/// participate in allocation identity matching.
struct PoolClientIdentity final {
    /// Opaque client id bytes. Local interfaces typically use ASCII names.
    std::array<uint8_t, 32> client_id{};
    /// Number of bytes used in `client_id`.
    uint8_t client_id_len = 0u;
    /// `true` when `mac` contains meaningful metadata.
    bool mac_valid = false;
    /// Optional link-layer address metadata.
    std::array<uint8_t, 6> mac{};
};

/// One allocated contiguous IPv4 block associated with one client identity.
struct PoolAllocation final {
    /// `true` when the structure contains a real allocation.
    bool valid = false;
    /// Pool generation this allocation belongs to.
    uint32_t generation = 0u;
    /// First address in the allocated block.
    uint32_t ip_start = 0u;
    /// Number of contiguous addresses in the block.
    uint16_t ip_count = 0u;
    /// Current allocation state.
    PoolAllocationState state = PoolAllocationState::Offered;
    /// Absolute expiration time in milliseconds, or `UINT64_MAX` for infinite.
    uint64_t expires_at_ms = 0u;
};

/// Lightweight listing view returned by allocation enumeration helpers.
struct PoolAllocationEntryView final {
    /// Allocation owner identity.
    PoolClientIdentity client{};
    /// Allocation details for the listed owner.
    PoolAllocation allocation{};
};

/// Compares two client identities by primary key bytes only.
/// @return `true` when `lhs` and `rhs` refer to the same pool client.
inline bool pool_client_identity_equals(const PoolClientIdentity& lhs, const PoolClientIdentity& rhs) {
    if (lhs.client_id_len != rhs.client_id_len) {
        return false;
    }
    for (size_t i = 0; i < lhs.client_id_len; ++i) {
        if (lhs.client_id[i] != rhs.client_id[i]) {
            return false;
        }
    }
    return true;
}

/// Builds a pool client identity from a string-like identifier.
///
/// Example:
/// @code
/// prf::net::pool::PoolClientIdentity id{};
/// if (prf::net::pool::make_pool_client_identity("us0", &id)) {
///     // Use id with acquire_committed(...)
/// }
/// @endcode
///
/// @param client_id Source identifier bytes.
/// @param out Output identity structure.
/// @return `true` when the identifier fits into the fixed buffer and output was written.
inline bool make_pool_client_identity(std::string_view client_id, PoolClientIdentity* out) {
    if (out == nullptr || client_id.empty() || client_id.size() > out->client_id.size()) {
        return false;
    }
    *out = {};
    out->client_id_len = static_cast<uint8_t>(client_id.size());
    for (size_t i = 0; i < client_id.size(); ++i) {
        out->client_id[i] = static_cast<uint8_t>(client_id[i]);
    }
    return true;
}

/// Classifies one IPv4 address against effective pool snapshot.
///
/// Classification is based on two independent checks:
/// - membership in effective pool subnet (`ip_start/subnet_mask`),
/// - membership in effective pool range (`ip_start..ip_start+ip_size-1`).
///
/// Invalid snapshots always classify as `OutsideSubnet`.
PoolIpClass classify_ip_against_pool(const PoolSnapshot& snapshot, uint32_t ip);

}  // namespace prf::net::pool
