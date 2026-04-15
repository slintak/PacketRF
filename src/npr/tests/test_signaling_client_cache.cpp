#include <array>
#include <cstdint>
#include <cstring>

#include <catch2/catch_test_macros.hpp>

#include "npr/protocol.hpp"
#include "npr/stats/signaling_client_cache.hpp"

namespace {

const npr::rf::SignalingWhoEntry* find_entry(
    const std::array<npr::rf::SignalingWhoEntry, npr::rf::SignalingClientCache::kMaxEntries>& entries,
    const size_t count,
    const uint8_t client_id
) {
    for (size_t i = 0; i < count; ++i) {
        if (entries[i].valid && entries[i].client_id == client_id) {
            return &entries[i];
        }
    }
    return nullptr;
}

}  // namespace

TEST_CASE("signaling_client_cache_keeps_shared_neighbor_view_for_master_and_self_reports") {
    npr::rf::SignalingClientCache cache{};

    cache.update_who(
        npr::protocol::kBroadcastClientId,
        0x02u,
        "OK5VAS-2",
        0xC0A80042u,
        2u,
        180u,
        15u,
        44,
        1'000'000u
    );
    cache.update_who(
        0x02u,
        0x02u,
        "OK5VAS-2",
        0xC0A80042u,
        2u,
        170u,
        20u,
        0,
        1'500'000u
    );

    std::array<npr::rf::SignalingWhoEntry, npr::rf::SignalingClientCache::kMaxEntries> snapshot{};
    const size_t active = cache.snapshot(snapshot.data(), snapshot.size());
    REQUIRE(active == 1u);

    const auto* entry = find_entry(snapshot, active, 0x02u);
    REQUIRE(entry != nullptr);
    CHECK(std::strcmp(entry->callsign, "OK5VAS-2") == 0);
    CHECK(entry->ip_start == 0xC0A80042u);
    CHECK(entry->ip_size == 2u);
    CHECK(entry->rssi_ul_valid);
    CHECK(entry->rssi_ul == 180u);
    CHECK(entry->ber_ul_valid);
    CHECK(entry->ber_ul == 15u);
    CHECK(entry->ta_valid);
    CHECK(entry->timing_advance == 44);
    CHECK(entry->rssi_dl_valid);
    CHECK(entry->rssi_dl == 170u);
    CHECK(entry->ber_dl_valid);
    CHECK(entry->ber_dl == 20u);
    CHECK(entry->last_seen_us == 1'500'000u);
}

TEST_CASE("signaling_client_cache_tracks_master_broadcast_entry_separately") {
    npr::rf::SignalingClientCache cache{};

    cache.update_who(
        0x03u,
        npr::protocol::kBroadcastClientId,
        "OK5VAS-RP",
        0xC0A80001u,
        0u,
        0u,
        0u,
        0,
        2'000'000u
    );

    std::array<npr::rf::SignalingWhoEntry, npr::rf::SignalingClientCache::kMaxEntries> snapshot{};
    const size_t active = cache.snapshot(snapshot.data(), snapshot.size());
    REQUIRE(active == 1u);

    const auto* entry = find_entry(snapshot, active, npr::protocol::kBroadcastClientId);
    REQUIRE(entry != nullptr);
    CHECK(std::strcmp(entry->callsign, "OK5VAS-RP") == 0);
    CHECK(entry->ip_start == 0xC0A80001u);
    CHECK(entry->ip_size == 0u);
    CHECK_FALSE(entry->rssi_ul_valid);
    CHECK_FALSE(entry->rssi_dl_valid);
    CHECK_FALSE(entry->ta_valid);
}

TEST_CASE("signaling_client_cache_local_rssi_augments_existing_neighbor_entry") {
    npr::rf::SignalingClientCache cache{};

    cache.update_who(
        npr::protocol::kBroadcastClientId,
        0x01u,
        "OK5VAS-1",
        0xC0A80041u,
        1u,
        190u,
        10u,
        22,
        3'000'000u
    );
    cache.update_local_rssi(0x01u, 175u, 3'100'000u);

    std::array<npr::rf::SignalingWhoEntry, npr::rf::SignalingClientCache::kMaxEntries> snapshot{};
    const size_t active = cache.snapshot(snapshot.data(), snapshot.size());
    REQUIRE(active == 1u);

    const auto* entry = find_entry(snapshot, active, 0x01u);
    REQUIRE(entry != nullptr);
    CHECK(entry->rssi_local_valid);
    CHECK(entry->rssi_local == 175u);
    CHECK(entry->last_local_rssi_seen_us == 3'100'000u);
}

TEST_CASE("signaling_client_cache_allows_explicit_ta_update_for_existing_entry") {
    npr::rf::SignalingClientCache cache{};

    cache.update_who(
        0x01u,
        0x01u,
        "OK5VAS-1",
        0xC0A80041u,
        1u,
        170u,
        20u,
        0,
        4'000'000u
    );
    cache.update_timing_advance(0x01u, 33, 4'100'000u);

    std::array<npr::rf::SignalingWhoEntry, npr::rf::SignalingClientCache::kMaxEntries> snapshot{};
    const size_t active = cache.snapshot(snapshot.data(), snapshot.size());
    REQUIRE(active == 1u);

    const auto* entry = find_entry(snapshot, active, 0x01u);
    REQUIRE(entry != nullptr);
    REQUIRE(entry->ta_valid);
    CHECK(entry->timing_advance == 33);
    CHECK(entry->last_seen_us == 4'100'000u);
}

TEST_CASE("signaling_client_cache_allows_explicit_uplink_rssi_update_for_existing_entry") {
    npr::rf::SignalingClientCache cache{};

    cache.update_who(
        0x01u,
        0x01u,
        "OK5VAS-1",
        0xC0A80041u,
        1u,
        170u,
        20u,
        0,
        5'000'000u
    );
    cache.update_uplink_rssi(0x01u, 188u);

    std::array<npr::rf::SignalingWhoEntry, npr::rf::SignalingClientCache::kMaxEntries> snapshot{};
    const size_t active = cache.snapshot(snapshot.data(), snapshot.size());
    REQUIRE(active == 1u);

    const auto* entry = find_entry(snapshot, active, 0x01u);
    REQUIRE(entry != nullptr);
    REQUIRE(entry->rssi_ul_valid);
    CHECK(entry->rssi_ul == 188u);
}

TEST_CASE("signaling_client_cache_prunes_entries_older_than_retention_window") {
    npr::rf::SignalingClientCache cache{};

    cache.update_who(
        npr::protocol::kBroadcastClientId,
        0x01u,
        "OK5VAS-1",
        0xC0A80041u,
        1u,
        170u,
        20u,
        0,
        1'000'000u
    );
    cache.update_who(
        npr::protocol::kBroadcastClientId,
        0x02u,
        "OK5VAS-2",
        0xC0A80042u,
        1u,
        171u,
        21u,
        0,
        1'900'000u
    );

    cache.prune_stale(2'000'001u, 500'000u);

    std::array<npr::rf::SignalingWhoEntry, npr::rf::SignalingClientCache::kMaxEntries> snapshot{};
    const size_t active = cache.snapshot(snapshot.data(), snapshot.size());
    REQUIRE(active == 1u);
    CHECK(find_entry(snapshot, active, 0x01u) == nullptr);
    REQUIRE(find_entry(snapshot, active, 0x02u) != nullptr);
}
