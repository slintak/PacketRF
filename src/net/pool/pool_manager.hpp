#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "config/spin_mutex.hpp"
#include "net/pool/pool_config.hpp"

/// Runtime pool manager and source publication interfaces.
///
/// The pool manager owns address block allocation, generation tracking, and
/// dynamic-source activation for a fixed set of scenario-provided `poolX`
/// config sections.
namespace prf::net::pool {

/// Sink used by runtime publishers of dynamic address ranges.
///
/// Current NPR slave runtime publishes `np2` snapshots through this interface.
/// Other protocols can reuse the same contract without depending on pool
/// internals.
class IPoolSourceSink {
public:
    virtual ~IPoolSourceSink() = default;
    /// Publishes or updates a dynamic source snapshot.
    /// @param source_interface Runtime source name, for example `np2`.
    /// @param snapshot Current source parameters.
    /// @return `true` when at least one matching dynamic pool was updated.
    virtual bool publish_source_snapshot(std::string_view source_interface, const PoolSourceSnapshot& snapshot) = 0;
    /// Clears a previously published dynamic source snapshot.
    /// @param source_interface Runtime source name, for example `np2`.
    /// @return `true` when at least one matching dynamic pool observed the clear.
    virtual bool clear_source_snapshot(std::string_view source_interface) = 0;
};

/// Fixed-footprint IPv4 pool manager for static and dynamic pools.
///
/// The manager is initialized once by a scenario with known `poolX` sections.
/// Each pool gets a fixed allocation budget derived from `max_allocations`; the
/// manager then serves `offer`, `commit`, `renew`, and `release` operations
/// without allocating heap memory per pool.
///
/// Typical usage:
/// @code
/// prf::net::pool::Ipv4PoolManager pools;
/// std::array<prf::net::pool::cfg::PoolConfigSection*, 2> sections{{&pool1, &pool2}};
/// if (pools.init(sections)) {
///     prf::net::pool::PoolAllocation alloc{};
///     auto client = prf::net::pool::PoolClientIdentity{};
///     prf::net::pool::make_pool_client_identity("us0", &client);
///     pools.acquire_committed("pool1", client, 1u, UINT64_MAX, &alloc);
/// }
/// @endcode
class Ipv4PoolManager final : public IPoolSourceSink {
public:
    /// Callback used by allocation enumeration helpers.
    using AllocationVisitorFn = bool (*)(const PoolAllocationEntryView& entry, void* user_ctx);

    /// Maximum number of scenario-provided pools supported by this runtime.
    static constexpr size_t kMaxPools = 8u;
    /// Global allocation entry budget shared across all pools.
    static constexpr size_t kMaxAllocationsTotal = 128u;

    /// Binds manager to scenario-owned pool config sections for whole runtime lifetime.
    ///
    /// Per-pool allocation budget is fixed here from `max_allocations`.
    /// Changing `max_allocations` in live config after init is unsupported and
    /// causes subsequent refresh-backed operations on that pool to fail until
    /// the manager is reinitialized.
    /// Binds the manager to scenario-owned pool sections.
    ///
    /// All sections must stay alive for the whole manager lifetime.
    ///
    /// @param sections Stable typed pool section pointers, usually `pool1..poolN`.
    /// @return `true` when all sections parsed successfully and fit into the global allocation budget.
    bool init(std::span<cfg::PoolConfigSection* const> sections);

    /// Returns the current effective snapshot of one pool.
    /// @param pool_section Section name such as `pool1`.
    /// @param out Output snapshot.
    /// @return `true` when the pool exists and current config refresh succeeded.
    bool snapshot_pool(std::string_view pool_section, PoolSnapshot* out) const;
    /// Classifies one IPv4 address against current effective pool snapshot.
    ///
    /// This helper refreshes named pool and then applies
    /// `classify_ip_against_pool(...)` on the resulting effective snapshot.
    ///
    /// @param pool_section Section name such as `pool1`.
    /// @param ip IPv4 address in host-order u32 representation.
    /// @param out_class Output class.
    /// @return `true` when pool exists, refresh succeeded, and output was written.
    bool classify_ip_in_pool(std::string_view pool_section, uint32_t ip, PoolIpClass* out_class) const;
    /// Acquires or reuses a committed allocation and returns the matching pool snapshot generation.
    ///
    /// This method closes races between allocation and snapshot fetch by doing
    /// both under one manager lock.
    ///
    /// @param pool_section Section name such as `pool1`.
    /// @param client Stable pool client identity.
    /// @param ip_count Number of contiguous addresses requested.
    /// @param expires_at_ms Absolute expiration time, or `UINT64_MAX`.
    /// @param out_allocation Output allocation, optional.
    /// @param out_snapshot Output effective pool snapshot for the same generation.
    /// @return `true` when allocation exists or was created successfully.
    bool acquire_committed_with_snapshot(
        std::string_view pool_section,
        const PoolClientIdentity& client,
        uint16_t ip_count,
        uint64_t expires_at_ms,
        PoolAllocation* out_allocation,
        PoolSnapshot* out_snapshot
    );

    /// Acquires or reuses a committed allocation for one client.
    ///
    /// Repeated calls with the same `client_id`, generation, and `ip_count`
    /// return the same allocation.
    ///
    /// @return `true` when a committed block exists or was created.
    bool acquire_committed(
        std::string_view pool_section,
        const PoolClientIdentity& client,
        uint16_t ip_count,
        uint64_t expires_at_ms,
        PoolAllocation* out
    );

    /// Offers a temporary block to a client without committing it yet.
    ///
    /// This is intended for future DHCP-style two-phase assignment.
    ///
    /// @return `true` when a temporary block exists or was created.
    bool offer_temporary(
        std::string_view pool_section,
        const PoolClientIdentity& client,
        uint16_t ip_count,
        uint64_t expires_at_ms,
        PoolAllocation* out
    );

    /// Converts an offered allocation into a committed one.
    /// @return `true` when the offered block matched `client` and `ip_start`.
    bool commit_offer(
        std::string_view pool_section,
        const PoolClientIdentity& client,
        uint32_t ip_start,
        uint64_t expires_at_ms,
        PoolAllocation* out
    );

    /// Extends lifetime of an existing committed allocation.
    /// @return `true` when a committed allocation for `client` was found.
    bool renew_allocation(
        std::string_view pool_section,
        const PoolClientIdentity& client,
        uint64_t expires_at_ms
    );

    /// Releases a committed or offered allocation belonging to one client.
    /// @return `true` when the client had an allocation in the named pool.
    bool release_allocation(std::string_view pool_section, const PoolClientIdentity& client);

    /// Enumerates current allocations for observability or tests.
    ///
    /// When `out` is null, the method still returns the total count.
    ///
    /// @param pool_section Section name such as `pool1`.
    /// @param out Optional output buffer.
    /// @param max_count Capacity of `out`.
    /// @return Number of active allocations currently stored for the pool.
    size_t list_allocations(std::string_view pool_section, PoolAllocationEntryView* out, size_t max_count) const;
    /// Visits active allocations without requiring a temporary output buffer.
    ///
    /// This is intended for observability code such as control endpoints that
    /// need to encode every lease into a response map while keeping stack usage
    /// predictable.
    ///
    /// Returning `false` from the visitor stops enumeration early.
    ///
    /// @param pool_section Section name such as `pool1`.
    /// @param visitor Per-allocation callback.
    /// @param user_ctx Opaque pointer forwarded to `visitor`.
    /// @return Number of active allocations observed before iteration stopped.
    size_t visit_allocations(std::string_view pool_section, AllocationVisitorFn visitor, void* user_ctx) const;

    /// Removes expired offers and leases from all configured pools.
    /// @param now_ms Current monotonic time in milliseconds.
    void service_timeouts(uint64_t now_ms);

    /// Updates all dynamic pools bound to one source interface.
    ///
    /// Example:
    /// @code
    /// prf::net::pool::PoolSourceSnapshot src{};
    /// src.valid = true;
    /// src.ip_start = 0x0A0A0001u;
    /// src.ip_size = 8u;
    /// src.subnet_mask = 0xFFFFFF00u;
    /// manager.publish_source_snapshot("np2", src);
    /// @endcode
    ///
    /// @return `true` when at least one dynamic pool accepted the update.
    bool publish_source_snapshot(std::string_view source_interface, const PoolSourceSnapshot& snapshot) override;
    /// Invalidates all dynamic pools bound to one source interface.
    /// @return `true` when at least one dynamic pool observed the clear.
    bool clear_source_snapshot(std::string_view source_interface) override;

private:
    struct AllocationEntry final {
        bool used = false;
        PoolClientIdentity client{};
        PoolAllocation allocation{};
    };

    struct PoolRuntimeRecord final {
        bool used = false;
        cfg::PoolConfigSection* section = nullptr;
        cfg::Ipv4PoolStaticConfig parsed_config{};
        bool parsed_config_valid = false;
        PoolSourceSnapshot source_snapshot{};
        PoolSnapshot effective_snapshot{};
        uint32_t next_candidate_offset = 0u;
        uint16_t allocation_start = 0u;
        uint16_t allocation_capacity = 0u;
    };

    static bool allocation_expired(const PoolAllocation& allocation, uint64_t now_ms);
    static bool client_identity_valid(const PoolClientIdentity& client);

    PoolRuntimeRecord* find_pool_locked(std::string_view pool_section);
    const PoolRuntimeRecord* find_pool_locked(std::string_view pool_section) const;
    bool refresh_pool_locked(PoolRuntimeRecord& record);
    static bool snapshots_equal(const PoolSnapshot& lhs, const PoolSnapshot& rhs);
    static bool source_snapshots_equal(const PoolSourceSnapshot& lhs, const PoolSourceSnapshot& rhs);
    static bool allocation_overlaps(const PoolAllocation& lhs, const PoolAllocation& rhs);
    static bool allocation_contains_ip(const PoolAllocation& allocation, uint32_t ip);
    static void copy_allocation_out(const AllocationEntry* entry, PoolAllocation* out);
    bool acquire_committed_locked(
        PoolRuntimeRecord& record,
        const PoolClientIdentity& client,
        uint16_t ip_count,
        uint64_t expires_at_ms,
        PoolAllocation* out
    );
    AllocationEntry* allocation_begin_locked(PoolRuntimeRecord& record);
    const AllocationEntry* allocation_begin_locked(const PoolRuntimeRecord& record) const;
    AllocationEntry* allocation_end_locked(PoolRuntimeRecord& record);
    const AllocationEntry* allocation_end_locked(const PoolRuntimeRecord& record) const;

    AllocationEntry* find_entry_by_client_locked(PoolRuntimeRecord& record, const PoolClientIdentity& client);
    const AllocationEntry* find_entry_by_client_locked(const PoolRuntimeRecord& record, const PoolClientIdentity& client) const;
    bool is_block_free_locked(const PoolRuntimeRecord& record, uint32_t ip_start, uint16_t ip_count, const AllocationEntry* ignored) const;
    uint32_t find_free_block_locked(const PoolRuntimeRecord& record, uint16_t ip_count, bool* out_found) const;
    AllocationEntry* find_unused_entry_locked(PoolRuntimeRecord& record);
    void clear_all_allocations_locked(PoolRuntimeRecord& record);
    void reserve_source_interface_ip_locked(PoolRuntimeRecord& record);
    bool apply_effective_snapshot_locked(PoolRuntimeRecord& record, const PoolSnapshot& snapshot);

    mutable prf::config::SpinMutex mutex_{};
    std::array<PoolRuntimeRecord, kMaxPools> pools_{};
    std::array<AllocationEntry, kMaxAllocationsTotal> allocation_storage_{};
    size_t pool_count_ = 0u;
    bool initialized_ = false;
};

}  // namespace prf::net::pool
