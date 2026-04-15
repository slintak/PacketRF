#include "npr/stats/signaling_client_cache.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <mutex>

#include "logger/logger.hpp"
#include "npr/protocol.hpp"

namespace {

constexpr uint64_t kUsPerSec = 1'000'000ull;
constexpr uint64_t kPeriodicLogUs = 10ull * kUsPerSec;
constexpr uint8_t kMaxSlaveClientId = npr::protocol::kMaxConnectedClientId;

float rssi_dbm_from_who(const uint8_t rssi_raw) {
    return (static_cast<float>(rssi_raw) / 2.0f) - 136.0f;
}

float ber_percent_from_who(const uint16_t ber_raw) {
    return static_cast<float>(ber_raw) / 500.0f;
}

float ta_km_from_who(const int16_t ta_raw) {
    return 0.15f * static_cast<float>(ta_raw);
}

void format_ipv4(const uint32_t ip, char* out, const size_t out_size) {
    if (out == nullptr || out_size == 0) {
        return;
    }
    std::snprintf(
        out,
        out_size,
        "%u.%u.%u.%u",
        static_cast<unsigned>((ip >> 24) & 0xFFu),
        static_cast<unsigned>((ip >> 16) & 0xFFu),
        static_cast<unsigned>((ip >> 8) & 0xFFu),
        static_cast<unsigned>(ip & 0xFFu)
    );
}

size_t who_entry_index(const uint8_t client_id) {
    const uint8_t normalized_id = static_cast<uint8_t>(client_id & npr::protocol::kClientIdMask);
    if (normalized_id <= kMaxSlaveClientId) {
        return static_cast<size_t>(normalized_id);
    }
    return npr::rf::SignalingClientCache::kMasterEntryIndex;
}

void callsign_to_display(const char* in, char* out, const size_t out_size) {
    if (out == nullptr || out_size == 0) {
        return;
    }
    out[0] = '\0';
    if (in == nullptr) {
        return;
    }
    size_t wr = 0;
    while (in[wr] != '\0' && (wr + 1u) < out_size) {
        const unsigned char c = static_cast<unsigned char>(in[wr]);
        out[wr] = std::isprint(c) ? static_cast<char>(c) : '?';
        ++wr;
    }
    out[wr] = '\0';
}

void format_opt_dbm(const bool valid, const uint8_t raw, char* out, const size_t out_size) {
    if (out == nullptr || out_size == 0u) {
        return;
    }
    if (!valid) {
        std::snprintf(out, out_size, "n/a");
        return;
    }
    std::snprintf(out, out_size, "%.1fdBm", static_cast<double>(rssi_dbm_from_who(raw)));
}

void format_opt_percent(const bool valid, const uint16_t raw, char* out, const size_t out_size) {
    if (out == nullptr || out_size == 0u) {
        return;
    }
    if (!valid) {
        std::snprintf(out, out_size, "n/a");
        return;
    }
    std::snprintf(out, out_size, "%.2f%%", static_cast<double>(ber_percent_from_who(raw)));
}

void format_opt_ta_km(const bool valid, const int16_t raw, char* out, const size_t out_size) {
    if (out == nullptr || out_size == 0u) {
        return;
    }
    if (!valid) {
        std::snprintf(out, out_size, "n/a");
        return;
    }
    std::snprintf(out, out_size, "%.2fkm", static_cast<double>(ta_km_from_who(raw)));
}

}  // namespace

namespace npr::rf {

void SignalingClientCache::reset() {
    std::lock_guard<SpinMutex> lock(mutex_);
    for (auto& entry : entries_) {
        entry = {};
    }
    last_periodic_log_us_ = 0;
}

void SignalingClientCache::update_who(
    const uint8_t source_client_id,
    const uint8_t who_client_id,
    const char* callsign,
    const uint32_t ip_start,
    const uint32_t ip_size,
    const uint8_t rssi,
    const uint16_t ber,
    const int16_t timing_advance,
    const uint64_t now_us
) {
    std::lock_guard<SpinMutex> lock(mutex_);
    const uint8_t normalized_who_id = static_cast<uint8_t>(who_client_id & npr::protocol::kClientIdMask);
    const uint8_t normalized_source_id = static_cast<uint8_t>(source_client_id & npr::protocol::kClientIdMask);
    auto& entry = entries_[who_entry_index(normalized_who_id)];
    entry.valid = true;
    entry.client_id = normalized_who_id;
    if (callsign != nullptr) {
        std::snprintf(entry.callsign, sizeof(entry.callsign), "%s", callsign);
    } else {
        std::snprintf(entry.callsign, sizeof(entry.callsign), "%s", "?");
    }
    entry.ip_start = ip_start;
    entry.ip_size = ip_size;
    entry.last_seen_us = now_us;

    if (normalized_who_id == npr::protocol::kBroadcastClientId) {
        return;
    }

    if (normalized_source_id == npr::protocol::kBroadcastClientId) {
        // WHO sent by master: per-client metrics are uplink quality at master.
        if (rssi != 0u) {
            entry.rssi_ul = rssi;
            entry.rssi_ul_valid = true;
        }
        entry.ber_ul = ber;
        entry.ber_ul_valid = true;
        entry.timing_advance = timing_advance;
        entry.ta_valid = true;
        return;
    }

    if (normalized_source_id <= kMaxSlaveClientId && normalized_source_id == normalized_who_id) {
        // WHO self-report sent by slave: metrics are downlink quality seen by that slave.
        if (rssi != 0u) {
            entry.rssi_dl = rssi;
            entry.rssi_dl_valid = true;
        }
        entry.ber_dl = ber;
        entry.ber_dl_valid = true;
    }
}

void SignalingClientCache::upsert_identity(
    const uint8_t who_client_id,
    const char* callsign,
    const uint32_t ip_start,
    const uint32_t ip_size,
    const uint64_t now_us
) {
    std::lock_guard<SpinMutex> lock(mutex_);
    const uint8_t normalized_who_id = static_cast<uint8_t>(who_client_id & npr::protocol::kClientIdMask);
    auto& entry = entries_[who_entry_index(normalized_who_id)];
    entry.valid = true;
    entry.client_id = normalized_who_id;
    if (callsign != nullptr) {
        std::snprintf(entry.callsign, sizeof(entry.callsign), "%s", callsign);
    } else {
        std::snprintf(entry.callsign, sizeof(entry.callsign), "%s", "?");
    }
    entry.ip_start = ip_start;
    entry.ip_size = ip_size;
    entry.last_seen_us = now_us;
}

void SignalingClientCache::update_local_rssi(
    const uint8_t client_id,
    const uint8_t rssi_local,
    const uint64_t now_us
) {
    std::lock_guard<SpinMutex> lock(mutex_);
    auto& entry = entries_[who_entry_index(client_id)];
    if (!entry.valid) {
        return;
    }
    entry.rssi_local_valid = true;
    entry.rssi_local = rssi_local;
    entry.last_local_rssi_seen_us = now_us;
}

void SignalingClientCache::update_uplink_rssi(const uint8_t who_client_id, const uint8_t rssi_ul) {
    std::lock_guard<SpinMutex> lock(mutex_);
    auto& entry = entries_[who_entry_index(who_client_id)];
    if (!entry.valid) {
        return;
    }
    entry.rssi_ul_valid = true;
    entry.rssi_ul = rssi_ul;
}

void SignalingClientCache::update_timing_advance(
    const uint8_t who_client_id,
    const int16_t timing_advance,
    const uint64_t now_us
) {
    std::lock_guard<SpinMutex> lock(mutex_);
    auto& entry = entries_[who_entry_index(who_client_id)];
    if (!entry.valid) {
        return;
    }
    entry.timing_advance = timing_advance;
    entry.ta_valid = true;
    entry.last_seen_us = now_us;
}

void SignalingClientCache::invalidate(const uint8_t who_client_id) {
    std::lock_guard<SpinMutex> lock(mutex_);
    entries_[who_entry_index(who_client_id)] = {};
}

void SignalingClientCache::prune_stale(const uint64_t now_us, const uint64_t max_age_us) {
    if (max_age_us == 0u) {
        return;
    }

    std::lock_guard<SpinMutex> lock(mutex_);
    for (auto& entry : entries_) {
        if (!entry.valid || entry.last_seen_us == 0u) {
            continue;
        }
        if ((now_us - entry.last_seen_us) <= max_age_us) {
            continue;
        }
        entry = {};
    }
}

void SignalingClientCache::log_periodic(const uint64_t now_us) {
    std::array<SignalingWhoEntry, kMaxEntries> snapshot_entries{};
    {
        std::lock_guard<SpinMutex> lock(mutex_);
        if ((now_us - last_periodic_log_us_) < kPeriodicLogUs) {
            return;
        }
        last_periodic_log_us_ = now_us;
        snapshot_entries = entries_;
    }

    size_t active_count = 0;
    for (const auto& entry : snapshot_entries) {
        if (entry.valid) {
            ++active_count;
        }
    }
    PRF_LOG_INFO("npr who-cache: active_entries=%lu", static_cast<unsigned long>(active_count));
    if (active_count == 0) {
        return;
    }

    for (const auto& entry : snapshot_entries) {
        if (!entry.valid) {
            continue;
        }
        char ip_start[20]{};
        format_ipv4(entry.ip_start, ip_start, sizeof(ip_start));
        char callsign_display[17]{};
        callsign_to_display(entry.callsign, callsign_display, sizeof(callsign_display));
        const uint64_t age_ms = (now_us - entry.last_seen_us) / 1000ull;
        const bool is_master_entry = (entry.client_id == npr::protocol::kBroadcastClientId);
        char rssi_ul_str[24]{};
        char rssi_dl_str[24]{};
        char rssi_local_str[24]{};
        char ber_ul_str[24]{};
        char ber_dl_str[24]{};
        char ta_str[24]{};

        const bool expose_client_metrics = !is_master_entry;
        format_opt_dbm(expose_client_metrics && entry.rssi_ul_valid, entry.rssi_ul, rssi_ul_str, sizeof(rssi_ul_str));
        format_opt_dbm(expose_client_metrics && entry.rssi_dl_valid, entry.rssi_dl, rssi_dl_str, sizeof(rssi_dl_str));
        format_opt_dbm(entry.rssi_local_valid, entry.rssi_local, rssi_local_str, sizeof(rssi_local_str));
        format_opt_percent(expose_client_metrics && entry.ber_ul_valid, entry.ber_ul, ber_ul_str, sizeof(ber_ul_str));
        format_opt_percent(expose_client_metrics && entry.ber_dl_valid, entry.ber_dl, ber_dl_str, sizeof(ber_dl_str));
        // TA is a per-entry property. Keep the log path simple and print it whenever
        // the cache entry carries a valid timing-advance sample, regardless of role.
        format_opt_ta_km(entry.ta_valid, entry.timing_advance, ta_str, sizeof(ta_str));

        PRF_LOG_INFO(
            "npr who: id=0x%02X call='%s' ip_start=%s ip_size=%lu rssi_ul=%s rssi_dl=%s rssi_local=%s ber_ul=%s ber_dl=%s ta=%s age_ms=%llu",
            static_cast<unsigned>(entry.client_id),
            callsign_display,
            ip_start,
            static_cast<unsigned long>(entry.ip_size),
            rssi_ul_str,
            rssi_dl_str,
            rssi_local_str,
            ber_ul_str,
            ber_dl_str,
            ta_str,
            static_cast<unsigned long long>(age_ms)
        );
    }
}

size_t SignalingClientCache::snapshot(SignalingWhoEntry* const out_entries, const size_t max_entries) const {
    if (out_entries == nullptr || max_entries == 0u) {
        return 0u;
    }
    std::lock_guard<SpinMutex> lock(mutex_);
    size_t out_count = 0u;
    for (const auto& entry : entries_) {
        if (!entry.valid) {
            continue;
        }
        if (out_count >= max_entries) {
            break;
        }
        out_entries[out_count++] = entry;
    }
    return out_count;
}

}  // namespace npr::rf
