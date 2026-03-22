#pragma once

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "config/backend.hpp"
#include "config/config_value.hpp"
#include "config/key_descriptor.hpp"
#include "config/section_schema.hpp"
#include "config/spin_mutex.hpp"

namespace prf::config {

class ConfigStore;
struct ConfigSectionState;

/// One pending config mutation applied against a single section snapshot.
///
/// The update list is evaluated as one logical unit by
/// `ConfigSectionView::apply_updates_atomically()`. Validation and normalizing
/// are performed against a temporary snapshot, so the live section state stays
/// untouched unless the whole batch is persisted successfully.
struct ConfigSectionUpdate final {
    std::string_view key{};
    ConfigValue value{};
};

namespace detail {

inline ConfigValue to_config_value(const bool value) { return ConfigValue(value); }
inline ConfigValue to_config_value(const int64_t value) { return ConfigValue(value); }
inline ConfigValue to_config_value(const uint64_t value) { return ConfigValue(value); }
inline ConfigValue to_config_value(const double value) { return ConfigValue(value); }
inline ConfigValue to_config_value(const std::string& value) { return ConfigValue(value); }
inline ConfigValue to_config_value(const char* value) { return ConfigValue(std::string(value != nullptr ? value : "")); }
inline ConfigValue to_config_value(const std::vector<uint8_t>& value) { return ConfigValue(value); }

inline bool from_config_value(const ConfigValue& value, bool* const out) { return value.as_bool(out); }
inline bool from_config_value(const ConfigValue& value, int64_t* const out) { return value.as_int64(out); }
inline bool from_config_value(const ConfigValue& value, uint64_t* const out) { return value.as_uint64(out); }
inline bool from_config_value(const ConfigValue& value, double* const out) { return value.as_double(out); }
inline bool from_config_value(const ConfigValue& value, std::string* const out) { return value.as_string(out); }
inline bool from_config_value(const ConfigValue& value, std::vector<uint8_t>* const out) { return value.as_bytes(out); }

}  // namespace detail

/// Mutable, section-scoped configuration view.
/// This type is the object injected into modules. It exposes only one section schema,
/// so modules cannot accidentally write keys from other sections.
class ConfigSectionView final {
public:
    ConfigSectionView() = default;

    /// Returns `true` when the view is bound to a live `ConfigStore` section.
    bool valid() const { return store_ != nullptr && static_cast<bool>(section_); }
    /// Returns section name, for example `npr1`.
    const char* section_name() const;
    /// Returns immutable key schema for this section.
    std::span<const SectionKeySpec> key_specs() const;

    /// Reads one key as generic `ConfigValue`.
    /// Missing keys are resolved to schema defaults.
    bool get_value(std::string_view key, ConfigValue* out) const;
    /// Stores one key value in-memory and marks section dirty.
    /// Data is persisted only after `commit()`.
    bool set_value(std::string_view key, const ConfigValue& value);
    /// Applies a batch of key updates as one atomic section mutation.
    ///
    /// The live in-memory snapshot is not modified until every update validates
    /// successfully and the staged snapshot is persisted through the backend.
    /// When persistence fails, the previously loaded section state remains
    /// intact.
    bool apply_updates_atomically(std::span<const ConfigSectionUpdate> updates, bool* out_invalid_update = nullptr);

    /// Typed read helper for boolean keys.
    bool get_bool(std::string_view key, bool* out) const;
    /// Typed read helper for signed integer keys.
    bool get_int64(std::string_view key, int64_t* out) const;
    /// Typed read helper for unsigned integer keys.
    bool get_uint64(std::string_view key, uint64_t* out) const;
    /// Typed read helper for floating-point keys.
    bool get_double(std::string_view key, double* out) const;
    /// Typed read helper for string keys.
    bool get_string(std::string_view key, std::string* out) const;
    /// Typed read helper for byte-array keys.
    bool get_bytes(std::string_view key, std::vector<uint8_t>* out) const;

    /// Typed write helper for boolean keys.
    bool set_bool(std::string_view key, bool value);
    /// Typed write helper for signed integer keys.
    bool set_int64(std::string_view key, int64_t value);
    /// Typed write helper for unsigned integer keys.
    bool set_uint64(std::string_view key, uint64_t value);
    /// Typed write helper for floating-point keys.
    bool set_double(std::string_view key, double value);
    /// Typed write helper for string keys.
    bool set_string(std::string_view key, std::string value);
    /// Typed write helper for byte-array keys.
    bool set_bytes(std::string_view key, std::vector<uint8_t> value);

    /// Reads one schema key using compile-time key descriptor type.
    /// @tparam Key Key descriptor generated by `CONFIG_DEFINE_KEY_STRUCT`.
    /// @param out Output value pointer.
    /// @return `true` when key exists in schema and type matches.
    template <typename Key>
    bool get(typename Key::value_type* const out) const {
        static_assert(
            is_key_descriptor_v<Key>,
            "Key descriptor must define value_type, name(), and default_value()."
        );
        if (out == nullptr) {
            return false;
        }
        ConfigValue value{};
        if (!get_value(Key::name(), &value)) {
            return false;
        }
        return detail::from_config_value(value, out);
    }

    /// Writes one schema key using compile-time key descriptor type.
    /// @tparam Key Key descriptor generated by `CONFIG_DEFINE_KEY_STRUCT`.
    /// @param value New in-memory value.
    /// @return `true` when key exists in schema and type matches.
    template <typename Key>
    bool set(const typename Key::value_type& value) {
        static_assert(
            is_key_descriptor_v<Key>,
            "Key descriptor must define value_type, name(), and default_value()."
        );
        return set_value(Key::name(), detail::to_config_value(value));
    }

    /// Persists this section if it is dirty.
    /// Uses backend atomic write semantics and keeps dirty flag on failure.
    bool commit();

private:
    friend class ConfigStore;

    ConfigSectionView(ConfigStore* store, std::shared_ptr<ConfigSectionState> section)
        : store_(store), section_(std::move(section)) {}

    ConfigStore* store_ = nullptr;
    std::shared_ptr<ConfigSectionState> section_{};
};

/// Internal mutable state for one configuration section.
/// Owns validated loaded values and section-level lock.
struct ConfigSectionState final {
    explicit ConfigSectionState(SectionSchema schema_in) : schema(std::move(schema_in)) {}

    SectionSchema schema;
    std::unordered_map<std::string, ConfigValue> loaded_values{};
    bool loaded = false;
    bool dirty = false;
    SpinMutex mutex{};
};

/// Runtime configuration orchestrator.
/// Performs lazy section loading, schema/type enforcement, default substitution,
/// dirty tracking, and persistence through `IConfigBackend`.
class ConfigStore final {
public:
    /// Constructs store with concrete persistence backend.
    explicit ConfigStore(std::shared_ptr<IConfigBackend> backend);

    /// Opens one section view bound to given schema.
    /// Reuses already opened section state when called repeatedly.
    ConfigSectionView open_section(const SectionSchema& schema);
    /// Commits all dirty sections currently opened in this store.
    bool commit_all();

private:
    friend class ConfigSectionView;

    /// Returns existing section state or creates a new one for schema.
    std::shared_ptr<ConfigSectionState> get_or_create_section(const SectionSchema& schema);
    /// Ensures section payload is loaded from backend, exactly once.
    bool ensure_loaded_locked(ConfigSectionState* section);
    /// Resolves effective value (stored value or schema default).
    bool get_effective_value_locked(ConfigSectionState* section, std::string_view key, ConfigValue* out);
    /// Stores validated value in section cache and marks section dirty.
    bool set_value_locked(ConfigSectionState* section, std::string_view key, const ConfigValue& value);
    /// Serializes and persists one section when dirty.
    bool commit_section_locked(ConfigSectionState* section);

    /// View adapter for locked get operation.
    bool get_value_for_view(const std::shared_ptr<ConfigSectionState>& section, std::string_view key, ConfigValue* out);
    /// View adapter for locked set operation.
    bool set_value_for_view(
        const std::shared_ptr<ConfigSectionState>& section,
        std::string_view key,
        const ConfigValue& value
    );
    /// View adapter for all-or-nothing update batches.
    bool apply_updates_for_view_atomically(
        const std::shared_ptr<ConfigSectionState>& section,
        std::span<const ConfigSectionUpdate> updates,
        bool* out_invalid_update
    );
    /// View adapter for locked commit operation.
    bool commit_section_for_view(const std::shared_ptr<ConfigSectionState>& section);

    /// Maps section name to persisted file name.
    static std::string section_file_name(std::string_view section_name);

    std::shared_ptr<IConfigBackend> backend_;
    SpinMutex sections_mutex_{};
    SpinMutex backend_mutex_{};
    std::unordered_map<std::string, std::shared_ptr<ConfigSectionState>> sections_{};
};

}  // namespace prf::config
