#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "config/backend.hpp"
#include "config/config_store.hpp"
#include "control/config_helpers.hpp"
#include "control/response_writer.hpp"
#include "control/request_args.hpp"
#include "control/tests/control_test_support.hpp"
#include "npr/config.hpp"
#include "tinycbor_test_utils.hpp"

namespace {

class InMemoryBackend final : public prf::config::IConfigBackend {
public:
    prf::config::ConfigReadStatus read_file(std::string_view relative_path, std::vector<uint8_t>* out_bytes) override {
        if (out_bytes == nullptr) {
            return prf::config::ConfigReadStatus::Error;
        }
        const auto it = files_.find(std::string(relative_path));
        if (it == files_.end()) {
            return prf::config::ConfigReadStatus::NotFound;
        }
        *out_bytes = it->second;
        return prf::config::ConfigReadStatus::Ok;
    }

    bool write_file_atomic(std::string_view relative_path, const std::vector<uint8_t>& bytes) override {
        ++write_attempts_;
        if (fail_writes_) {
            return false;
        }
        files_[std::string(relative_path)] = bytes;
        return true;
    }

    bool remove_file(std::string_view relative_path) override {
        files_.erase(std::string(relative_path));
        return true;
    }

    void set_fail_writes(const bool fail) { fail_writes_ = fail; }
    size_t write_attempts() const { return write_attempts_; }

private:
    std::map<std::string, std::vector<uint8_t>> files_{};
    bool fail_writes_ = false;
    size_t write_attempts_ = 0u;
};

const prf::test::TestCborValue* find_key(const prf::test::TestTextMap& map, const std::string_view key) {
    return prf::test::find_text_key(map, std::string(key));
}

prf::test::TestTextMap decode_writer_payload(prf::control::ResponseWriter* const writer) {
    REQUIRE(writer != nullptr);
    const std::span<const uint8_t> payload = writer->payload();
    std::vector<uint8_t> bytes(payload.begin(), payload.end());
    prf::test::TestTextMap map{};
    REQUIRE(prf::test::decode_control_data_values_map(bytes, &map));
    return map;
}

template <size_t N>
struct RequestArgsFixture final {
    std::array<prf::control::RequestArgView, N> args{};
    std::array<std::string, N> strings{};
    std::array<std::vector<uint8_t>, N> bytes{};

    std::span<const prf::control::RequestArgView> build(const prf::test::TestTextMap& input) {
        REQUIRE(input.size() <= args.size());

        size_t count = 0u;
        for (const auto& [key, value] : input) {
            auto& out = args[count];
            out.key = key;

            bool b = false;
            int64_t i = 0;
            uint64_t u = 0;
            double d = 0.0;
            if (value.as_bool(&b)) {
                out.value.type = prf::control::RequestValueType::Bool;
                out.value.bool_value = b;
            } else if (value.as_int64(&i)) {
                out.value.type = prf::control::RequestValueType::Int64;
                out.value.int64_value = i;
            } else if (value.as_uint64(&u)) {
                out.value.type = prf::control::RequestValueType::UInt64;
                out.value.uint64_value = u;
            } else if (value.as_double(&d)) {
                out.value.type = prf::control::RequestValueType::Double;
                out.value.double_value = d;
            } else if (value.as_string(&strings[count])) {
                out.value.type = prf::control::RequestValueType::String;
                out.value.string_value = strings[count];
            } else {
                REQUIRE(value.as_bytes(&bytes[count]));
                out.value.type = prf::control::RequestValueType::Bytes;
                out.value.bytes_value = bytes[count];
            }
            ++count;
        }

        return std::span<const prf::control::RequestArgView>(args.data(), input.size());
    }
};

}  // namespace

TEST_CASE("control_helpers.encode_section_wire_values_exports_current_config_values") {
    auto backend = std::make_shared<InMemoryBackend>();
    prf::config::ConfigStore store(backend);
    npr::cfg::NprConfigSection config(store.open_section(npr::cfg::make_npr_section_schema("npr1")));
    REQUIRE(config.set<npr::cfg::Callsign>("OK5VAS-RP"));
    REQUIRE(config.set<npr::cfg::CenterFrequencyMhz>(437.125));
    REQUIRE(config.raw_view().commit());

    std::array<uint8_t, 512> buffer{};
    prf::control::ResponseWriter response{std::span<uint8_t>(buffer)};
    REQUIRE(response.wire_start_map(config.raw_view().key_specs().size()));
    REQUIRE(prf::control::encode_section_wire_values(config, &response));
    const auto map = decode_writer_payload(&response);

    std::string callsign{};
    REQUIRE(find_key(map, "callsign") != nullptr);
    REQUIRE(find_key(map, "callsign")->as_string(&callsign));
    CHECK(callsign == "OK5VAS-RP");

    double freq = 0.0;
    REQUIRE(find_key(map, "center_frequency_mhz") != nullptr);
    REQUIRE(find_key(map, "center_frequency_mhz")->as_double(&freq));
    CHECK(freq == 437.125);
}

TEST_CASE("control_helpers.encode_section_wire_values_exports_master_pool_key") {
    auto backend = std::make_shared<InMemoryBackend>();
    prf::config::ConfigStore store(backend);
    npr::cfg::NprConfigSection config(store.open_section(npr::cfg::make_npr_section_schema("npr1")));
    REQUIRE(config.set<npr::cfg::MasterPool>("pool3"));
    REQUIRE(config.raw_view().commit());

    std::array<uint8_t, 512> buffer{};
    prf::control::ResponseWriter response{std::span<uint8_t>(buffer)};
    REQUIRE(response.wire_start_map(config.raw_view().key_specs().size()));
    REQUIRE(prf::control::encode_section_wire_values(config, &response));
    const auto map = decode_writer_payload(&response);

    std::string master_pool{};
    REQUIRE(find_key(map, "master_pool") != nullptr);
    REQUIRE(find_key(map, "master_pool")->as_string(&master_pool));
    CHECK(master_pool == "pool3");
}

TEST_CASE("control_helpers.apply_section_update_commits_and_returns_current_snapshot") {
    auto backend = std::make_shared<InMemoryBackend>();
    prf::config::ConfigStore store(backend);
    npr::cfg::NprConfigSection config(store.open_section(npr::cfg::make_npr_section_schema("npr1")));
    REQUIRE(config.set<npr::cfg::Callsign>("N0CALL"));
    REQUIRE(config.raw_view().commit());

    prf::test::TestTextMap args{
        {"callsign", prf::test::TestCborValue(std::string("OK5VAS-RP"))},
    };
    RequestArgsFixture<1> arg_fixture{};
    const prf::control::Request request{
        .path = "/interface/np2/set",
        .args = arg_fixture.build(args),
    };
    std::array<uint8_t, 512> buffer{};
    prf::control::ResponseWriter response{std::span<uint8_t>(buffer)};

    REQUIRE(prf::control::apply_section_update_wire(request, request.path, &response, config));
    CHECK(response.ok());

    const auto map = decode_writer_payload(&response);
    std::string callsign{};
    REQUIRE(find_key(map, "callsign") != nullptr);
    REQUIRE(find_key(map, "callsign")->as_string(&callsign));
    CHECK(callsign == "OK5VAS-RP");
}

TEST_CASE("control_helpers.apply_section_update_accepts_pool_string_values") {
    auto backend = std::make_shared<InMemoryBackend>();
    prf::config::ConfigStore store(backend);
    npr::cfg::NprConfigSection config(store.open_section(npr::cfg::make_npr_section_schema("npr1")));

    prf::test::TestTextMap args{
        {"master_pool", prf::test::TestCborValue(std::string("pool2"))},
        {"slave_requested_ip_size", prf::test::TestCborValue(uint64_t{1})},
    };
    RequestArgsFixture<2> arg_fixture{};
    const prf::control::Request request{
        .path = "/interface/np2/set",
        .args = arg_fixture.build(args),
    };
    std::array<uint8_t, 512> buffer{};
    prf::control::ResponseWriter response{std::span<uint8_t>(buffer)};

    REQUIRE(prf::control::apply_section_update_wire(request, request.path, &response, config));
    CHECK(response.ok());

    std::string master_pool{};
    REQUIRE(config.get<npr::cfg::MasterPool>(&master_pool));
    CHECK(master_pool == "pool2");
    uint64_t slave_requested_ip_size = 0u;
    REQUIRE(config.get<npr::cfg::SlaveRequestedIpSize>(&slave_requested_ip_size));
    CHECK(slave_requested_ip_size == 2u);

    const auto map = decode_writer_payload(&response);
    std::string master_pool_wire{};
    REQUIRE(find_key(map, "master_pool") != nullptr);
    REQUIRE(find_key(map, "master_pool")->as_string(&master_pool_wire));
    CHECK(master_pool_wire == "pool2");
    uint64_t slave_requested_ip_size_wire = 0u;
    REQUIRE(find_key(map, "slave_requested_ip_size") != nullptr);
    REQUIRE(find_key(map, "slave_requested_ip_size")->as_uint64(&slave_requested_ip_size_wire));
    CHECK(slave_requested_ip_size_wire == 2u);
}

TEST_CASE("control_helpers.apply_section_update_accepts_non_negative_int64_for_uint64_keys") {
    auto backend = std::make_shared<InMemoryBackend>();
    prf::config::ConfigStore store(backend);
    npr::cfg::NprConfigSection config(store.open_section(npr::cfg::make_npr_section_schema("npr1")));

    prf::test::TestTextMap args{
        {"modulation_id", prf::test::TestCborValue(int64_t{24})},
        {"network_id", prf::test::TestCborValue(int64_t{10})},
        {"tx_power_raw", prf::test::TestCborValue(int64_t{1})},
    };
    RequestArgsFixture<3> arg_fixture{};
    const prf::control::Request request{
        .path = "/interface/np2/set",
        .args = arg_fixture.build(args),
    };
    std::array<uint8_t, 512> buffer{};
    prf::control::ResponseWriter response{std::span<uint8_t>(buffer)};

    REQUIRE(prf::control::apply_section_update_wire(request, request.path, &response, config));
    CHECK(response.ok());

    uint64_t modulation_id = 0u;
    uint64_t network_id = 0u;
    uint64_t tx_power_raw = 0u;
    REQUIRE(config.get<npr::cfg::ModulationId>(&modulation_id));
    REQUIRE(config.get<npr::cfg::NetworkId>(&network_id));
    REQUIRE(config.get<npr::cfg::TxPowerRaw>(&tx_power_raw));
    CHECK(modulation_id == 24u);
    CHECK(network_id == 10u);
    CHECK(tx_power_raw == 1u);
}

TEST_CASE("control_helpers.apply_section_update_accepts_double_for_npr_frequency_keys") {
    auto backend = std::make_shared<InMemoryBackend>();
    prf::config::ConfigStore store(backend);
    npr::cfg::NprConfigSection config(store.open_section(npr::cfg::make_npr_section_schema("npr1")));

    prf::test::TestTextMap args{
        {"center_frequency_mhz", prf::test::TestCborValue(437.0)},
        {"freq_shift_mhz", prf::test::TestCborValue(-6.2)},
    };
    RequestArgsFixture<2> arg_fixture{};
    const prf::control::Request request{
        .path = "/interface/np2/set",
        .args = arg_fixture.build(args),
    };
    std::array<uint8_t, 512> buffer{};
    prf::control::ResponseWriter response{std::span<uint8_t>(buffer)};

    REQUIRE(prf::control::apply_section_update_wire(request, request.path, &response, config));
    CHECK(response.ok());

    double center = 0.0;
    double shift = 0.0;
    REQUIRE(config.get<npr::cfg::CenterFrequencyMhz>(&center));
    REQUIRE(config.get<npr::cfg::FreqShiftMhz>(&shift));
    CHECK(center > 436.999);
    CHECK(center < 437.001);
    CHECK(shift > -6.201);
    CHECK(shift < -6.199);

    // Explicit zero shift must also be accepted (regression guard for HIL path).
    prf::test::TestTextMap zero_args{
        {"freq_shift_mhz", prf::test::TestCborValue(0.0)},
    };
    RequestArgsFixture<1> zero_arg_fixture{};
    const prf::control::Request zero_request{
        .path = "/interface/np2/set",
        .args = zero_arg_fixture.build(zero_args),
    };
    std::array<uint8_t, 512> zero_buffer{};
    prf::control::ResponseWriter zero_response{std::span<uint8_t>(zero_buffer)};

    REQUIRE(prf::control::apply_section_update_wire(zero_request, zero_request.path, &zero_response, config));
    CHECK(zero_response.ok());
    REQUIRE(config.get<npr::cfg::FreqShiftMhz>(&shift));
    CHECK(shift > -0.001);
    CHECK(shift < 0.001);
}

TEST_CASE("control_helpers.apply_section_update_rejects_empty_requests") {
    auto backend = std::make_shared<InMemoryBackend>();
    prf::config::ConfigStore store(backend);
    npr::cfg::NprConfigSection config(store.open_section(npr::cfg::make_npr_section_schema("npr1")));
    prf::test::TestTextMap args{};
    RequestArgsFixture<0> arg_fixture{};
    const prf::control::Request request{
        .path = "/interface/np2/set",
        .args = arg_fixture.build(args),
    };
    std::array<uint8_t, 512> buffer{};
    prf::control::ResponseWriter response{std::span<uint8_t>(buffer)};

    CHECK_FALSE(prf::control::apply_section_update_wire(request, request.path, &response, config));
    CHECK(std::string(response.error_code()) == prf::control::to_string(prf::control::ErrorCode::InvalidRequest));
}

TEST_CASE("control_helpers.apply_section_update_keeps_live_state_when_one_key_is_invalid") {
    auto backend = std::make_shared<InMemoryBackend>();
    prf::config::ConfigStore store(backend);
    npr::cfg::NprConfigSection config(store.open_section(npr::cfg::make_npr_section_schema("npr1")));
    REQUIRE(config.set<npr::cfg::Callsign>("N0CALL"));
    REQUIRE(config.set<npr::cfg::CenterFrequencyMhz>(437.125));
    REQUIRE(config.raw_view().commit());

    prf::test::TestTextMap args{
        {"callsign", prf::test::TestCborValue(std::string("OK1ABC"))},
        {"center_frequency_mhz", prf::test::TestCborValue(std::string("invalid-type"))},
    };
    RequestArgsFixture<2> arg_fixture{};
    const prf::control::Request request{
        .path = "/interface/np2/set",
        .args = arg_fixture.build(args),
    };
    std::array<uint8_t, 512> buffer{};
    prf::control::ResponseWriter response{std::span<uint8_t>(buffer)};

    CHECK_FALSE(prf::control::apply_section_update_wire(request, request.path, &response, config));
    CHECK(std::string(response.error_code()) == prf::control::to_string(prf::control::ErrorCode::InvalidRequest));

    std::string callsign{};
    double freq = 0.0;
    REQUIRE(config.get<npr::cfg::Callsign>(&callsign));
    REQUIRE(config.get<npr::cfg::CenterFrequencyMhz>(&freq));
    CHECK(callsign == "N0CALL");
    CHECK(freq == 437.125);
}

TEST_CASE("control_helpers.apply_section_update_keeps_live_state_when_commit_fails") {
    auto backend = std::make_shared<InMemoryBackend>();
    prf::config::ConfigStore store(backend);
    npr::cfg::NprConfigSection config(store.open_section(npr::cfg::make_npr_section_schema("npr1")));
    REQUIRE(config.set<npr::cfg::Callsign>("N0CALL"));
    REQUIRE(config.set<npr::cfg::CenterFrequencyMhz>(437.125));
    REQUIRE(config.raw_view().commit());

    backend->set_fail_writes(true);

    prf::test::TestTextMap args{
        {"callsign", prf::test::TestCborValue(std::string("OK1ABC"))},
    };
    RequestArgsFixture<1> arg_fixture{};
    const prf::control::Request request{
        .path = "/interface/np2/set",
        .args = arg_fixture.build(args),
    };
    std::array<uint8_t, 512> buffer{};
    prf::control::ResponseWriter response{std::span<uint8_t>(buffer)};

    CHECK_FALSE(prf::control::apply_section_update_wire(request, request.path, &response, config));
    CHECK(std::string(response.error_code()) == prf::control::to_string(prf::control::ErrorCode::ServiceUnavailable));
    CHECK(backend->write_attempts() >= 2u);

    std::string callsign{};
    REQUIRE(config.get<npr::cfg::Callsign>(&callsign));
    CHECK(callsign == "N0CALL");
}

TEST_CASE("control_helpers.read_request_args_support_bool_and_fixed_bytes") {
    const std::array<uint8_t, 16> expected{
        0x00u, 0x11u, 0x22u, 0x33u, 0x44u, 0x55u, 0x66u, 0x77u,
        0x88u, 0x99u, 0xAAu, 0xBBu, 0xCCu, 0xDDu, 0xEEu, 0xFFu,
    };
    prf::test::TestTextMap args{
        {"trusted", prf::test::TestCborValue(true)},
        {"key_id", prf::test::TestCborValue(std::vector<uint8_t>(expected.begin(), expected.end()))},
    };
    RequestArgsFixture<2> arg_fixture{};
    const prf::control::Request request{
        .path = "/crypto/keys/set-flags",
        .args = arg_fixture.build(args),
    };

    bool trusted = false;
    bool trusted_present = false;
    REQUIRE(prf::control::read_bool_optional(request, "trusted", &trusted, &trusted_present));
    CHECK(trusted_present);
    CHECK(trusted);

    bool missing = true;
    bool missing_present = true;
    REQUIRE(prf::control::read_bool_optional(request, "admin", &missing, &missing_present));
    CHECK_FALSE(missing_present);

    std::array<uint8_t, 16> key_id{};
    REQUIRE(prf::control::read_fixed_bytes_arg(request, "key_id", &key_id));
    CHECK(key_id == expected);
}
