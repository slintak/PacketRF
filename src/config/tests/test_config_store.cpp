#include <array>
#include <atomic>
#include <filesystem>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "config/backend.hpp"
#include "config/config_store.hpp"
#include "config/unix_file_backend.hpp"
#include "test_support.hpp"
#include "tinycbor_test_utils.hpp"

namespace {

using prf::config::ConfigStore;
using prf::config::ConfigValue;
using prf::config::IConfigBackend;
using prf::config::SectionKeySpec;
using prf::config::SectionSchema;
using prf::config::UnixFileConfigBackend;
using prf::config::test_support::make_sample_schema;
using prf::config::test_support::make_temp_dir;

class FailingMemoryBackend final : public IConfigBackend {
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

}  // namespace

TEST_CASE("config_store.missing_file_returns_defaults") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<UnixFileConfigBackend>(root);
    ConfigStore store(backend);
    auto view = store.open_section(make_sample_schema("npr1"));

    bool enabled = false;
    uint64_t count = 0u;
    std::string name{};

    REQUIRE(view.get_bool("enabled", &enabled));
    REQUIRE(view.get_uint64("count", &count));
    REQUIRE(view.get_string("name", &name));

    CHECK(enabled);
    CHECK(count == 7u);
    CHECK(name == "default-name");

    std::filesystem::remove_all(root);
}

TEST_CASE("config_store.set_commit_and_reload_roundtrip") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<UnixFileConfigBackend>(root);

    {
        ConfigStore store(backend);
        auto view = store.open_section(make_sample_schema("npr1"));
        REQUIRE(view.set_bool("enabled", false));
        REQUIRE(view.set_uint64("count", 42u));
        REQUIRE(view.set_string("name", "custom-name"));
        REQUIRE(view.commit());
    }

    {
        ConfigStore store(backend);
        auto view = store.open_section(make_sample_schema("npr1"));
        bool enabled = true;
        uint64_t count = 0u;
        std::string name{};
        REQUIRE(view.get_bool("enabled", &enabled));
        REQUIRE(view.get_uint64("count", &count));
        REQUIRE(view.get_string("name", &name));
        CHECK_FALSE(enabled);
        CHECK(count == 42u);
        CHECK(name == "custom-name");
    }

    std::filesystem::remove_all(root);
}

TEST_CASE("config_store.unknown_keys_are_pruned_on_commit") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<UnixFileConfigBackend>(root);

    prf::test::TestTextMap seeded{};
    seeded.emplace_back("enabled", prf::test::TestCborValue(true));
    seeded.emplace_back("unknown_future_key", prf::test::TestCborValue(static_cast<uint64_t>(999u)));
    std::vector<uint8_t> seeded_bytes{};
    REQUIRE(prf::test::encode_text_keyed_map(seeded, &seeded_bytes));
    REQUIRE(backend->write_file_atomic("npr1.cbor", seeded_bytes));

    ConfigStore store(backend);
    auto view = store.open_section(make_sample_schema("npr1"));
    bool enabled = false;
    REQUIRE(view.get_bool("enabled", &enabled));
    CHECK(enabled);
    REQUIRE(view.commit());

    std::vector<uint8_t> committed{};
    CHECK(backend->read_file("npr1.cbor", &committed) == prf::config::ConfigReadStatus::NotFound);

    std::filesystem::remove_all(root);
}

TEST_CASE("config_store.invalid_cbor_falls_back_to_defaults_and_rewrites_on_commit") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<UnixFileConfigBackend>(root);

    const std::vector<uint8_t> invalid_payload = {0x01u, 0x02u, 0x03u, 0x04u};
    REQUIRE(backend->write_file_atomic("npr1.cbor", invalid_payload));

    ConfigStore store(backend);
    auto view = store.open_section(make_sample_schema("npr1"));

    uint64_t count = 0u;
    REQUIRE(view.get_uint64("count", &count));
    CHECK(count == 7u);
    REQUIRE(view.commit());

    std::vector<uint8_t> repaired{};
    CHECK(backend->read_file("npr1.cbor", &repaired) == prf::config::ConfigReadStatus::NotFound);

    std::filesystem::remove_all(root);
}

TEST_CASE("config_store_wrong_type_uses_default_and_rewrites_on_commit") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<UnixFileConfigBackend>(root);

    prf::test::TestTextMap seeded{};
    seeded.emplace_back("enabled", prf::test::TestCborValue(static_cast<uint64_t>(1u)));
    seeded.emplace_back("count", prf::test::TestCborValue(static_cast<uint64_t>(88u)));
    seeded.emplace_back("name", prf::test::TestCborValue(std::string("name-x")));
    std::vector<uint8_t> seeded_bytes{};
    REQUIRE(prf::test::encode_text_keyed_map(seeded, &seeded_bytes));
    REQUIRE(backend->write_file_atomic("npr1.cbor", seeded_bytes));

    ConfigStore store(backend);
    auto view = store.open_section(make_sample_schema("npr1"));

    bool enabled = false;
    REQUIRE(view.get_bool("enabled", &enabled));
    CHECK(enabled);
    REQUIRE(view.commit());

    std::vector<uint8_t> committed{};
    REQUIRE(backend->read_file("npr1.cbor", &committed) == prf::config::ConfigReadStatus::Ok);
    prf::test::TestTextMap decoded{};
    REQUIRE(prf::test::decode_text_keyed_map(committed, &decoded));
    for (const auto& [key, value] : decoded) {
        if (key == "enabled") {
            CHECK(value.type() == prf::test::TestCborValueType::Bool);
        }
    }

    std::filesystem::remove_all(root);
}

TEST_CASE("config_store.commit_prunes_default_equivalent_values") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<UnixFileConfigBackend>(root);

    ConfigStore store(backend);
    auto view = store.open_section(make_sample_schema("npr1"));

    REQUIRE(view.set_bool("enabled", true));
    REQUIRE(view.set_uint64("count", 7u));
    REQUIRE(view.set_string("name", "default-name"));
    REQUIRE(view.commit());

    std::vector<uint8_t> bytes{};
    CHECK(backend->read_file("npr1.cbor", &bytes) == prf::config::ConfigReadStatus::NotFound);

    std::filesystem::remove_all(root);
}

TEST_CASE("config_store.load_prunes_default_equivalent_values_from_existing_payload") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<UnixFileConfigBackend>(root);

    prf::test::TestTextMap seeded{};
    seeded.emplace_back("enabled", prf::test::TestCborValue(true));
    seeded.emplace_back("count", prf::test::TestCborValue(static_cast<uint64_t>(7u)));
    seeded.emplace_back("name", prf::test::TestCborValue(std::string("default-name")));
    std::vector<uint8_t> seeded_bytes{};
    REQUIRE(prf::test::encode_text_keyed_map(seeded, &seeded_bytes));
    REQUIRE(backend->write_file_atomic("npr1.cbor", seeded_bytes));

    ConfigStore store(backend);
    auto view = store.open_section(make_sample_schema("npr1"));

    bool enabled = false;
    uint64_t count = 0u;
    std::string name{};
    REQUIRE(view.get_bool("enabled", &enabled));
    REQUIRE(view.get_uint64("count", &count));
    REQUIRE(view.get_string("name", &name));
    CHECK(enabled);
    CHECK(count == 7u);
    CHECK(name == "default-name");

    REQUIRE(view.commit());

    std::vector<uint8_t> bytes{};
    CHECK(backend->read_file("npr1.cbor", &bytes) == prf::config::ConfigReadStatus::NotFound);

    std::filesystem::remove_all(root);
}

TEST_CASE("config_store.commit_only_writes_dirty_sections") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<UnixFileConfigBackend>(root);

    ConfigStore store(backend);
    auto s1 = store.open_section(make_sample_schema("npr1"));
    auto s2 = store.open_section(make_sample_schema("npr2"));

    REQUIRE(s1.set_uint64("count", 123u));
    REQUIRE(store.commit_all());

    std::vector<uint8_t> bytes1{};
    std::vector<uint8_t> bytes2{};
    CHECK(backend->read_file("npr1.cbor", &bytes1) == prf::config::ConfigReadStatus::Ok);
    CHECK(backend->read_file("npr2.cbor", &bytes2) == prf::config::ConfigReadStatus::NotFound);
    (void)s2;

    std::filesystem::remove_all(root);
}

TEST_CASE("config_store.sections_are_isolated") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<UnixFileConfigBackend>(root);
    ConfigStore store(backend);
    auto a = store.open_section(make_sample_schema("npr1"));
    auto b = store.open_section(make_sample_schema("npr2"));

    REQUIRE(a.set_string("name", "npr-one"));
    REQUIRE(a.commit());

    std::string name_a{};
    std::string name_b{};
    REQUIRE(a.get_string("name", &name_a));
    REQUIRE(b.get_string("name", &name_b));
    CHECK(name_a == "npr-one");
    CHECK(name_b == "default-name");

    std::filesystem::remove_all(root);
}

TEST_CASE("config_store.concurrent_access_same_section") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<UnixFileConfigBackend>(root);
    ConfigStore store(backend);
    auto view = store.open_section(make_sample_schema("npr1"));

    std::atomic<bool> ok{true};
    std::vector<std::thread> threads{};
    for (size_t t = 0u; t < 4u; ++t) {
        threads.emplace_back([view, t, &ok]() mutable {
            for (uint64_t i = 0u; i < 200u; ++i) {
                const uint64_t value = (i + 1u) * static_cast<uint64_t>(t + 1u);
                if (!view.set_uint64("count", value)) {
                    ok.store(false);
                    break;
                }
                uint64_t readback = 0u;
                if (!view.get_uint64("count", &readback)) {
                    ok.store(false);
                    break;
                }
            }
        });
    }
    for (auto& thread : threads) {
        thread.join();
    }
    REQUIRE(ok.load());
    REQUIRE(view.commit());

    std::filesystem::remove_all(root);
}

TEST_CASE("config_store.set_applies_value_normalizer_validator") {
    const std::filesystem::path root = make_temp_dir();
    auto backend = std::make_shared<UnixFileConfigBackend>(root);
    ConfigStore store(backend);

    std::vector<SectionKeySpec> keys{};
    keys.push_back(SectionKeySpec{
        "tx_power_raw",
        ConfigValue(static_cast<uint64_t>(5u)),
        &prf::config::validator_u64_mask<0x7Fu>,
    });
    auto view = store.open_section(SectionSchema("npr1", std::move(keys)));

    REQUIRE(view.set_uint64("tx_power_raw", 0xFFu));
    uint64_t tx_power_raw = 0u;
    REQUIRE(view.get_uint64("tx_power_raw", &tx_power_raw));
    CHECK(tx_power_raw == 0x7Fu);
    REQUIRE(view.commit());

    std::filesystem::remove_all(root);
}

TEST_CASE("config_store.atomic_apply_keeps_snapshot_when_validation_fails") {
    auto backend = std::make_shared<FailingMemoryBackend>();
    ConfigStore store(backend);
    auto view = store.open_section(make_sample_schema("npr1"));

    REQUIRE(view.set_bool("enabled", false));
    REQUIRE(view.set_uint64("count", 42u));
    REQUIRE(view.commit());

    const std::array updates{
        prf::config::ConfigSectionUpdate{"count", ConfigValue(static_cast<uint64_t>(99u))},
        prf::config::ConfigSectionUpdate{"enabled", ConfigValue(std::string("bad-type"))},
    };
    bool invalid_update = false;
    CHECK_FALSE(view.apply_updates_atomically(updates, &invalid_update));
    CHECK(invalid_update);

    bool enabled = true;
    uint64_t count = 0u;
    REQUIRE(view.get_bool("enabled", &enabled));
    REQUIRE(view.get_uint64("count", &count));
    CHECK_FALSE(enabled);
    CHECK(count == 42u);
}

TEST_CASE("config_store.atomic_apply_keeps_snapshot_when_backend_write_fails") {
    auto backend = std::make_shared<FailingMemoryBackend>();
    ConfigStore store(backend);
    auto view = store.open_section(make_sample_schema("npr1"));

    REQUIRE(view.set_string("name", "baseline"));
    REQUIRE(view.commit());
    backend->set_fail_writes(true);

    const std::array updates{
        prf::config::ConfigSectionUpdate{"name", ConfigValue(std::string("candidate"))},
    };
    bool invalid_update = false;
    CHECK_FALSE(view.apply_updates_atomically(updates, &invalid_update));
    CHECK_FALSE(invalid_update);
    CHECK(backend->write_attempts() >= 2u);

    std::string name{};
    REQUIRE(view.get_string("name", &name));
    CHECK(name == "baseline");
}

TEST_CASE("config_store.rejected_atomic_apply_does_not_leak_into_later_commit") {
    auto backend = std::make_shared<FailingMemoryBackend>();
    ConfigStore store(backend);
    auto view = store.open_section(make_sample_schema("npr1"));

    REQUIRE(view.set_string("name", "baseline"));
    REQUIRE(view.set_uint64("count", 7u));
    REQUIRE(view.commit());

    const std::array rejected_updates{
        prf::config::ConfigSectionUpdate{"name", ConfigValue(std::string("leaked"))},
        prf::config::ConfigSectionUpdate{"enabled", ConfigValue(std::string("bad-type"))},
    };
    bool invalid_update = false;
    CHECK_FALSE(view.apply_updates_atomically(rejected_updates, &invalid_update));
    CHECK(invalid_update);

    REQUIRE(view.set_uint64("count", 88u));
    REQUIRE(view.commit());

    std::string name{};
    uint64_t count = 0u;
    REQUIRE(view.get_string("name", &name));
    REQUIRE(view.get_uint64("count", &count));
    CHECK(name == "baseline");
    CHECK(count == 88u);
}
