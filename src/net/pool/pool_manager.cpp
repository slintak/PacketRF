#include "net/pool/pool_manager.hpp"

#include <limits>
#include <mutex>
#include <string_view>

#include "logger/logger.hpp"

namespace {

constexpr uint64_t kInfiniteLease = std::numeric_limits<uint64_t>::max();

prf::net::pool::PoolSnapshot make_snapshot_from_config(const prf::net::pool::cfg::Ipv4PoolStaticConfig& config) {
    prf::net::pool::PoolSnapshot snapshot{};
    snapshot.configured = config.enabled;
    snapshot.valid = config.enabled;
    snapshot.ip_start = config.ip_start;
    snapshot.ip_size = config.ip_size;
    snapshot.subnet_mask = config.subnet_mask;
    snapshot.gateway_active = config.gateway_active;
    snapshot.gateway = config.gateway;
    snapshot.dns_active = config.dns_active;
    snapshot.dns_server = config.dns_server;
    return snapshot;
}

prf::net::pool::PoolSnapshot make_snapshot_from_source(const prf::net::pool::PoolSourceSnapshot& source, const bool configured) {
    prf::net::pool::PoolSnapshot snapshot{};
    snapshot.configured = configured;
    snapshot.valid = configured && prf::net::pool::cfg::pool_source_snapshot_is_valid(source);
    snapshot.ip_start = source.ip_start;
    snapshot.ip_size = source.ip_size;
    snapshot.subnet_mask = source.subnet_mask;
    snapshot.gateway_active = source.gateway_active;
    snapshot.gateway = source.gateway;
    snapshot.dns_active = source.dns_active;
    snapshot.dns_server = source.dns_server;
    return snapshot;
}

}  // namespace

namespace prf::net::pool {

bool Ipv4PoolManager::init(std::span<cfg::PoolConfigSection* const> sections) {
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    if (sections.size() > kMaxPools) {
        return false;
    }

    for (auto& pool : pools_) {
        pool = {};
    }
    for (auto& entry : allocation_storage_) {
        entry = {};
    }
    pool_count_ = sections.size();
    size_t allocation_cursor = 0u;

    for (size_t i = 0; i < sections.size(); ++i) {
        if (sections[i] == nullptr || !sections[i]->valid()) {
            return false;
        }
        auto parsed = cfg::parse_pool_config(*sections[i]);
        if (!parsed.has_value()) {
            return false;
        }
        PoolRuntimeRecord& record = pools_[i];
        record.used = true;
        record.section = sections[i];
        record.parsed_config = *parsed;
        record.parsed_config_valid = true;
        if (allocation_cursor + record.parsed_config.max_allocations > allocation_storage_.size()) {
            return false;
        }
        record.allocation_start = static_cast<uint16_t>(allocation_cursor);
        record.allocation_capacity = record.parsed_config.max_allocations;
        allocation_cursor += record.parsed_config.max_allocations;
        if (!refresh_pool_locked(record)) {
            return false;
        }
    }

    for (size_t i = 0; i < pool_count_; ++i) {
        const PoolRuntimeRecord& lhs = pools_[i];
        if (!lhs.used || !lhs.parsed_config.enabled || lhs.parsed_config.type != PoolType::Dynamic) {
            continue;
        }
        for (size_t j = i + 1u; j < pool_count_; ++j) {
            const PoolRuntimeRecord& rhs = pools_[j];
            if (!rhs.used || !rhs.parsed_config.enabled || rhs.parsed_config.type != PoolType::Dynamic) {
                continue;
            }
            if (lhs.parsed_config.source_interface == rhs.parsed_config.source_interface) {
                return false;
            }
        }
    }

    initialized_ = true;
    return true;
}

bool Ipv4PoolManager::snapshot_pool(std::string_view pool_section, PoolSnapshot* const out) const {
    if (out == nullptr) {
        return false;
    }
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    PoolRuntimeRecord* const record = const_cast<Ipv4PoolManager*>(this)->find_pool_locked(pool_section);
    if (record == nullptr) {
        return false;
    }
    if (!const_cast<Ipv4PoolManager*>(this)->refresh_pool_locked(*record)) {
        return false;
    }
    *out = record->effective_snapshot;
    return true;
}

bool Ipv4PoolManager::classify_ip_in_pool(
    const std::string_view pool_section,
    const uint32_t ip,
    PoolIpClass* const out_class
) const {
    if (out_class == nullptr) {
        return false;
    }
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    PoolRuntimeRecord* const record = const_cast<Ipv4PoolManager*>(this)->find_pool_locked(pool_section);
    if (record == nullptr) {
        return false;
    }
    if (!const_cast<Ipv4PoolManager*>(this)->refresh_pool_locked(*record)) {
        return false;
    }
    *out_class = classify_ip_against_pool(record->effective_snapshot, ip);
    return true;
}

bool Ipv4PoolManager::acquire_committed(
    std::string_view pool_section,
    const PoolClientIdentity& client,
    const uint16_t ip_count,
    const uint64_t expires_at_ms,
    PoolAllocation* const out
) {
    if (!client_identity_valid(client) || ip_count == 0u) {
        return false;
    }
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    PoolRuntimeRecord* const record = find_pool_locked(pool_section);
    if (record == nullptr || !refresh_pool_locked(*record) || !record->effective_snapshot.valid) {
        return false;
    }
    return acquire_committed_locked(*record, client, ip_count, expires_at_ms, out);
}

bool Ipv4PoolManager::acquire_committed_with_snapshot(
    std::string_view pool_section,
    const PoolClientIdentity& client,
    const uint16_t ip_count,
    const uint64_t expires_at_ms,
    PoolAllocation* const out_allocation,
    PoolSnapshot* const out_snapshot
) {
    if (!client_identity_valid(client) || ip_count == 0u || out_snapshot == nullptr) {
        return false;
    }
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    PoolRuntimeRecord* const record = find_pool_locked(pool_section);
    if (record == nullptr || !refresh_pool_locked(*record) || !record->effective_snapshot.valid) {
        return false;
    }
    if (!acquire_committed_locked(*record, client, ip_count, expires_at_ms, out_allocation)) {
        return false;
    }
    *out_snapshot = record->effective_snapshot;
    return true;
}

bool Ipv4PoolManager::acquire_committed_locked(
    PoolRuntimeRecord& record,
    const PoolClientIdentity& client,
    const uint16_t ip_count,
    const uint64_t expires_at_ms,
    PoolAllocation* const out
) {
    AllocationEntry* const existing = find_entry_by_client_locked(record, client);
    if (existing != nullptr) {
        if (existing->allocation.state != PoolAllocationState::Committed || existing->allocation.generation != record.effective_snapshot.generation) {
            return false;
        }
        if (existing->allocation.ip_count != ip_count) {
            return false;
        }
        existing->allocation.expires_at_ms = expires_at_ms;
        copy_allocation_out(existing, out);
        return true;
    }

    bool found = false;
    const uint32_t ip_start = find_free_block_locked(record, ip_count, &found);
    if (!found) {
        PRF_LOG_WARNING(
            "pool %s allocation failed: exhausted ip_start=%lu size=%lu request=%u",
            record.section != nullptr ? record.section->raw_view().section_name() : "?",
            static_cast<unsigned long>(record.effective_snapshot.ip_start),
            static_cast<unsigned long>(record.effective_snapshot.ip_size),
            static_cast<unsigned>(ip_count)
        );
        return false;
    }
    AllocationEntry* const entry = find_unused_entry_locked(record);
    if (entry == nullptr) {
        return false;
    }
    entry->used = true;
    entry->client = client;
    entry->allocation.valid = true;
    entry->allocation.generation = record.effective_snapshot.generation;
    entry->allocation.ip_start = ip_start;
    entry->allocation.ip_count = ip_count;
    entry->allocation.state = PoolAllocationState::Committed;
    entry->allocation.expires_at_ms = expires_at_ms;
    record.next_candidate_offset = (ip_start - record.effective_snapshot.ip_start) + ip_count;
    copy_allocation_out(entry, out);
    return true;
}

bool Ipv4PoolManager::offer_temporary(
    std::string_view pool_section,
    const PoolClientIdentity& client,
    const uint16_t ip_count,
    const uint64_t expires_at_ms,
    PoolAllocation* const out
) {
    if (!client_identity_valid(client) || ip_count == 0u || expires_at_ms == 0u) {
        return false;
    }
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    PoolRuntimeRecord* const record = find_pool_locked(pool_section);
    if (record == nullptr || !refresh_pool_locked(*record) || !record->effective_snapshot.valid) {
        return false;
    }

    AllocationEntry* const existing = find_entry_by_client_locked(*record, client);
    if (existing != nullptr) {
        if (existing->allocation.generation != record->effective_snapshot.generation || existing->allocation.ip_count != ip_count) {
            return false;
        }
        existing->allocation.expires_at_ms = expires_at_ms;
        copy_allocation_out(existing, out);
        return true;
    }

    bool found = false;
    const uint32_t ip_start = find_free_block_locked(*record, ip_count, &found);
    if (!found) {
        PRF_LOG_WARNING(
            "pool %s allocation failed: exhausted ip_start=%lu size=%lu request=%u",
            record->section != nullptr ? record->section->raw_view().section_name() : "?",
            static_cast<unsigned long>(record->effective_snapshot.ip_start),
            static_cast<unsigned long>(record->effective_snapshot.ip_size),
            static_cast<unsigned>(ip_count)
        );
        return false;
    }
    AllocationEntry* const entry = find_unused_entry_locked(*record);
    if (entry == nullptr) {
        return false;
    }
    entry->used = true;
    entry->client = client;
    entry->allocation.valid = true;
    entry->allocation.generation = record->effective_snapshot.generation;
    entry->allocation.ip_start = ip_start;
    entry->allocation.ip_count = ip_count;
    entry->allocation.state = PoolAllocationState::Offered;
    entry->allocation.expires_at_ms = expires_at_ms;
    record->next_candidate_offset = (ip_start - record->effective_snapshot.ip_start) + ip_count;
    copy_allocation_out(entry, out);
    return true;
}

bool Ipv4PoolManager::commit_offer(
    std::string_view pool_section,
    const PoolClientIdentity& client,
    const uint32_t ip_start,
    const uint64_t expires_at_ms,
    PoolAllocation* const out
) {
    if (!client_identity_valid(client)) {
        return false;
    }
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    PoolRuntimeRecord* const record = find_pool_locked(pool_section);
    if (record == nullptr || !refresh_pool_locked(*record) || !record->effective_snapshot.valid) {
        return false;
    }
    AllocationEntry* const entry = find_entry_by_client_locked(*record, client);
    if (entry == nullptr || entry->allocation.state != PoolAllocationState::Offered || entry->allocation.ip_start != ip_start) {
        return false;
    }
    entry->allocation.state = PoolAllocationState::Committed;
    entry->allocation.expires_at_ms = expires_at_ms;
    copy_allocation_out(entry, out);
    return true;
}

bool Ipv4PoolManager::renew_allocation(
    std::string_view pool_section,
    const PoolClientIdentity& client,
    const uint64_t expires_at_ms
) {
    if (!client_identity_valid(client)) {
        return false;
    }
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    PoolRuntimeRecord* const record = find_pool_locked(pool_section);
    if (record == nullptr || !refresh_pool_locked(*record)) {
        return false;
    }
    AllocationEntry* const entry = find_entry_by_client_locked(*record, client);
    if (entry == nullptr || entry->allocation.state != PoolAllocationState::Committed) {
        return false;
    }
    entry->allocation.expires_at_ms = expires_at_ms;
    return true;
}

bool Ipv4PoolManager::release_allocation(std::string_view pool_section, const PoolClientIdentity& client) {
    if (!client_identity_valid(client)) {
        return false;
    }
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    PoolRuntimeRecord* const record = find_pool_locked(pool_section);
    if (record == nullptr || !refresh_pool_locked(*record)) {
        return false;
    }
    AllocationEntry* const entry = find_entry_by_client_locked(*record, client);
    if (entry == nullptr) {
        return false;
    }
    *entry = {};
    return true;
}

size_t Ipv4PoolManager::list_allocations(
    std::string_view pool_section,
    PoolAllocationEntryView* const out,
    const size_t max_count
) const {
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    const PoolRuntimeRecord* const record = find_pool_locked(pool_section);
    if (record == nullptr) {
        return 0u;
    }
    size_t count = 0u;
    for (const AllocationEntry* entry = allocation_begin_locked(*const_cast<PoolRuntimeRecord*>(record));
         entry != allocation_end_locked(*const_cast<PoolRuntimeRecord*>(record));
         ++entry) {
        if (!entry->used) {
            continue;
        }
        if (out != nullptr && count < max_count) {
            out[count].client = entry->client;
            out[count].allocation = entry->allocation;
        }
        ++count;
    }
    return count;
}

size_t Ipv4PoolManager::visit_allocations(
    const std::string_view pool_section,
    const AllocationVisitorFn visitor,
    void* const user_ctx
) const {
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    const PoolRuntimeRecord* const record = find_pool_locked(pool_section);
    if (record == nullptr) {
        return 0u;
    }
    size_t count = 0u;
    for (const AllocationEntry* entry = allocation_begin_locked(*const_cast<PoolRuntimeRecord*>(record));
         entry != allocation_end_locked(*const_cast<PoolRuntimeRecord*>(record));
         ++entry) {
        if (!entry->used) {
            continue;
        }
        ++count;
        if (visitor == nullptr) {
            continue;
        }
        PoolAllocationEntryView view{};
        view.client = entry->client;
        view.allocation = entry->allocation;
        if (!visitor(view, user_ctx)) {
            break;
        }
    }
    return count;
}

void Ipv4PoolManager::service_timeouts(const uint64_t now_ms) {
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    for (size_t i = 0; i < pool_count_; ++i) {
        PoolRuntimeRecord& record = pools_[i];
        if (!record.used) {
            continue;
        }
        (void)refresh_pool_locked(record);
        for (AllocationEntry* entry = allocation_begin_locked(record); entry != allocation_end_locked(record); ++entry) {
            if (!entry->used || !allocation_expired(entry->allocation, now_ms)) {
                continue;
            }
            *entry = {};
        }
    }
}

bool Ipv4PoolManager::publish_source_snapshot(std::string_view source_interface, const PoolSourceSnapshot& snapshot) {
    if (source_interface.empty()) {
        return false;
    }
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    bool updated = false;
    for (size_t i = 0; i < pool_count_; ++i) {
        PoolRuntimeRecord& record = pools_[i];
        if (!record.used || !record.parsed_config_valid || record.parsed_config.type != PoolType::Dynamic) {
            continue;
        }
        if (record.parsed_config.source_interface != source_interface) {
            continue;
        }
        record.source_snapshot = snapshot;
        record.source_snapshot.valid = snapshot.valid;
        updated = refresh_pool_locked(record) || updated;
    }
    return updated;
}

bool Ipv4PoolManager::clear_source_snapshot(std::string_view source_interface) {
    if (source_interface.empty()) {
        return false;
    }
    std::lock_guard<prf::config::SpinMutex> lock(mutex_);
    bool updated = false;
    for (size_t i = 0; i < pool_count_; ++i) {
        PoolRuntimeRecord& record = pools_[i];
        if (!record.used || !record.parsed_config_valid || record.parsed_config.type != PoolType::Dynamic) {
            continue;
        }
        if (record.parsed_config.source_interface != source_interface) {
            continue;
        }
        if (!record.source_snapshot.valid && record.effective_snapshot.configured && !record.effective_snapshot.valid) {
            updated = true;
            continue;
        }
        record.source_snapshot = {};
        updated = refresh_pool_locked(record) || updated;
    }
    return updated;
}

bool Ipv4PoolManager::allocation_expired(const PoolAllocation& allocation, const uint64_t now_ms) {
    return allocation.valid && allocation.expires_at_ms != kInfiniteLease && allocation.expires_at_ms <= now_ms;
}

bool Ipv4PoolManager::client_identity_valid(const PoolClientIdentity& client) {
    return client.client_id_len > 0u && client.client_id_len <= client.client_id.size();
}

Ipv4PoolManager::PoolRuntimeRecord* Ipv4PoolManager::find_pool_locked(const std::string_view pool_section) {
    for (size_t i = 0; i < pool_count_; ++i) {
        PoolRuntimeRecord& record = pools_[i];
        if (record.used && record.section != nullptr && pool_section == record.section->raw_view().section_name()) {
            return &record;
        }
    }
    return nullptr;
}

const Ipv4PoolManager::PoolRuntimeRecord* Ipv4PoolManager::find_pool_locked(const std::string_view pool_section) const {
    for (size_t i = 0; i < pool_count_; ++i) {
        const PoolRuntimeRecord& record = pools_[i];
        if (record.used && record.section != nullptr && pool_section == record.section->raw_view().section_name()) {
            return &record;
        }
    }
    return nullptr;
}

bool Ipv4PoolManager::refresh_pool_locked(PoolRuntimeRecord& record) {
    if (record.section == nullptr || !record.section->valid()) {
        return false;
    }
    auto parsed = cfg::parse_pool_config(*record.section);
    if (!parsed.has_value()) {
        record.parsed_config_valid = false;
        return false;
    }
    if (parsed->max_allocations != record.allocation_capacity) {
        record.parsed_config_valid = false;
        return false;
    }

    record.parsed_config = *parsed;
    record.parsed_config_valid = true;
    PoolSnapshot next_snapshot{};
    if (!record.parsed_config.enabled) {
        next_snapshot.configured = false;
        next_snapshot.valid = false;
    } else if (record.parsed_config.type == PoolType::Static) {
        next_snapshot = make_snapshot_from_config(record.parsed_config);
    } else {
        next_snapshot = make_snapshot_from_source(record.source_snapshot, true);
    }

    return apply_effective_snapshot_locked(record, next_snapshot);
}

bool Ipv4PoolManager::snapshots_equal(const PoolSnapshot& lhs, const PoolSnapshot& rhs) {
    return
        lhs.configured == rhs.configured &&
        lhs.valid == rhs.valid &&
        lhs.ip_start == rhs.ip_start &&
        lhs.ip_size == rhs.ip_size &&
        lhs.subnet_mask == rhs.subnet_mask &&
        lhs.gateway_active == rhs.gateway_active &&
        lhs.gateway == rhs.gateway &&
        lhs.dns_active == rhs.dns_active &&
        lhs.dns_server == rhs.dns_server;
}

bool Ipv4PoolManager::source_snapshots_equal(const PoolSourceSnapshot& lhs, const PoolSourceSnapshot& rhs) {
    return
        lhs.valid == rhs.valid &&
        lhs.source_revision == rhs.source_revision &&
        lhs.ip_start == rhs.ip_start &&
        lhs.ip_size == rhs.ip_size &&
        lhs.subnet_mask == rhs.subnet_mask &&
        lhs.gateway_active == rhs.gateway_active &&
        lhs.gateway == rhs.gateway &&
        lhs.dns_active == rhs.dns_active &&
        lhs.dns_server == rhs.dns_server &&
        lhs.interface_ip_valid == rhs.interface_ip_valid &&
        lhs.interface_ip == rhs.interface_ip;
}

bool Ipv4PoolManager::allocation_overlaps(const PoolAllocation& lhs, const PoolAllocation& rhs) {
    if (!lhs.valid || !rhs.valid) {
        return false;
    }
    const uint32_t lhs_end = lhs.ip_start + lhs.ip_count - 1u;
    const uint32_t rhs_end = rhs.ip_start + rhs.ip_count - 1u;
    return lhs.ip_start <= rhs_end && rhs.ip_start <= lhs_end;
}

bool Ipv4PoolManager::allocation_contains_ip(const PoolAllocation& allocation, const uint32_t ip) {
    if (!allocation.valid) {
        return false;
    }
    return ip >= allocation.ip_start && ip < (allocation.ip_start + allocation.ip_count);
}

void Ipv4PoolManager::copy_allocation_out(const AllocationEntry* const entry, PoolAllocation* const out) {
    if (entry != nullptr && out != nullptr) {
        *out = entry->allocation;
    }
}

Ipv4PoolManager::AllocationEntry* Ipv4PoolManager::find_entry_by_client_locked(
    PoolRuntimeRecord& record,
    const PoolClientIdentity& client
) {
    for (AllocationEntry* entry = allocation_begin_locked(record); entry != allocation_end_locked(record); ++entry) {
        if (entry->used && pool_client_identity_equals(entry->client, client)) {
            return entry;
        }
    }
    return nullptr;
}

const Ipv4PoolManager::AllocationEntry* Ipv4PoolManager::find_entry_by_client_locked(
    const PoolRuntimeRecord& record,
    const PoolClientIdentity& client
) const {
    for (const AllocationEntry* entry = allocation_begin_locked(record); entry != allocation_end_locked(record); ++entry) {
        if (entry->used && pool_client_identity_equals(entry->client, client)) {
            return entry;
        }
    }
    return nullptr;
}

Ipv4PoolManager::AllocationEntry* Ipv4PoolManager::allocation_begin_locked(PoolRuntimeRecord& record) {
    return allocation_storage_.data() + record.allocation_start;
}

const Ipv4PoolManager::AllocationEntry* Ipv4PoolManager::allocation_begin_locked(const PoolRuntimeRecord& record) const {
    return allocation_storage_.data() + record.allocation_start;
}

Ipv4PoolManager::AllocationEntry* Ipv4PoolManager::allocation_end_locked(PoolRuntimeRecord& record) {
    return allocation_begin_locked(record) + record.allocation_capacity;
}

const Ipv4PoolManager::AllocationEntry* Ipv4PoolManager::allocation_end_locked(const PoolRuntimeRecord& record) const {
    return allocation_begin_locked(record) + record.allocation_capacity;
}

bool Ipv4PoolManager::is_block_free_locked(
    const PoolRuntimeRecord& record,
    const uint32_t ip_start,
    const uint16_t ip_count,
    const AllocationEntry* const ignored
) const {
    if (!record.effective_snapshot.valid || ip_count == 0u) {
        return false;
    }
    const uint64_t pool_end = static_cast<uint64_t>(record.effective_snapshot.ip_start) + record.effective_snapshot.ip_size;
    const uint64_t block_end = static_cast<uint64_t>(ip_start) + ip_count;
    if (ip_start < record.effective_snapshot.ip_start || block_end > pool_end) {
        return false;
    }
    PoolAllocation candidate{};
    candidate.valid = true;
    candidate.ip_start = ip_start;
    candidate.ip_count = ip_count;
    for (const AllocationEntry* entry = allocation_begin_locked(record); entry != allocation_end_locked(record); ++entry) {
        if (!entry->used || entry == ignored) {
            continue;
        }
        if (allocation_overlaps(candidate, entry->allocation)) {
            return false;
        }
    }
    return true;
}

uint32_t Ipv4PoolManager::find_free_block_locked(const PoolRuntimeRecord& record, const uint16_t ip_count, bool* const out_found) const {
    if (out_found == nullptr) {
        return 0u;
    }
    *out_found = false;
    if (!record.effective_snapshot.valid || ip_count == 0u || ip_count > record.effective_snapshot.ip_size) {
        return 0u;
    }
    const uint32_t pool_start = record.effective_snapshot.ip_start;
    const uint32_t pool_size = record.effective_snapshot.ip_size;
    const uint32_t scan_start = (pool_size == 0u) ? 0u : (record.next_candidate_offset % pool_size);
    for (uint32_t step = 0u; step < pool_size; ++step) {
        const uint32_t offset = (scan_start + step) % pool_size;
        const uint32_t candidate = pool_start + offset;
        if (is_block_free_locked(record, candidate, ip_count, nullptr)) {
            *out_found = true;
            return candidate;
        }
    }
    return 0u;
}

Ipv4PoolManager::AllocationEntry* Ipv4PoolManager::find_unused_entry_locked(PoolRuntimeRecord& record) {
    for (AllocationEntry* entry = allocation_begin_locked(record); entry != allocation_end_locked(record); ++entry) {
        if (!entry->used) {
            return entry;
        }
    }
    return nullptr;
}

void Ipv4PoolManager::clear_all_allocations_locked(PoolRuntimeRecord& record) {
    for (AllocationEntry* entry = allocation_begin_locked(record); entry != allocation_end_locked(record); ++entry) {
        *entry = {};
    }
    record.next_candidate_offset = 0u;
}

void Ipv4PoolManager::reserve_source_interface_ip_locked(PoolRuntimeRecord& record) {
    if (!record.effective_snapshot.valid || record.parsed_config.type != PoolType::Dynamic || !record.source_snapshot.interface_ip_valid) {
        return;
    }
    const uint32_t interface_ip = record.source_snapshot.interface_ip;
    if (interface_ip < record.effective_snapshot.ip_start ||
        interface_ip >= (record.effective_snapshot.ip_start + record.effective_snapshot.ip_size)) {
        return;
    }
    PoolClientIdentity client{};
    if (!make_pool_client_identity(record.parsed_config.source_interface, &client)) {
        return;
    }
    AllocationEntry* const entry = find_unused_entry_locked(record);
    if (entry == nullptr) {
        return;
    }
    entry->used = true;
    entry->client = client;
    entry->allocation.valid = true;
    entry->allocation.generation = record.effective_snapshot.generation;
    entry->allocation.ip_start = interface_ip;
    entry->allocation.ip_count = 1u;
    entry->allocation.state = PoolAllocationState::Committed;
    entry->allocation.expires_at_ms = kInfiniteLease;
}

bool Ipv4PoolManager::apply_effective_snapshot_locked(PoolRuntimeRecord& record, const PoolSnapshot& snapshot) {
    const bool changed = !snapshots_equal(record.effective_snapshot, snapshot);
    if (!changed) {
        return true;
    }
    const uint32_t next_generation =
        (record.effective_snapshot.generation == 0u) ? 1u : (record.effective_snapshot.generation + 1u);
    record.effective_snapshot = snapshot;
    record.effective_snapshot.generation = next_generation;
    clear_all_allocations_locked(record);
    reserve_source_interface_ip_locked(record);
    return true;
}

}  // namespace prf::net::pool
