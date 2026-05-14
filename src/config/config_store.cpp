#include "config/config_store.hpp"

#include <algorithm>
#include <mutex>
#include <string_view>
#include <vector>

#include "tinycbor/tinycbor_helpers.hpp"

namespace prf::config {

namespace {

bool scalar_to_config_value(const prf::tinycbor_helpers::ScalarValue& in, ConfigValue* const out) {
    if (out == nullptr) {
        return false;
    }
    if (const auto* b = std::get_if<bool>(&in)) {
        *out = ConfigValue(*b);
        return true;
    }
    if (const auto* u = std::get_if<uint64_t>(&in)) {
        *out = ConfigValue(*u);
        return true;
    }
    if (const auto* i = std::get_if<int64_t>(&in)) {
        *out = ConfigValue(*i);
        return true;
    }
    if (const auto* d = std::get_if<double>(&in)) {
        *out = ConfigValue(*d);
        return true;
    }
    if (const auto* s = std::get_if<std::string>(&in)) {
        *out = ConfigValue(*s);
        return true;
    }
    const auto* bytes = std::get_if<std::vector<uint8_t>>(&in);
    if (bytes == nullptr) {
        return false;
    }
    *out = ConfigValue(*bytes);
    return true;
}

bool config_value_to_scalar(const ConfigValue& in, prf::tinycbor_helpers::ScalarValue* const out) {
    if (out == nullptr) {
        return false;
    }
    bool b = false;
    int64_t i = 0;
    uint64_t u = 0;
    double d = 0.0;
    std::string s{};
    std::vector<uint8_t> bytes{};
    switch (in.type()) {
        case ConfigValueType::Bool:
            return in.as_bool(&b) ? ((*out = b), true) : false;
        case ConfigValueType::Int64:
            return in.as_int64(&i) ? ((*out = i), true) : false;
        case ConfigValueType::UInt64:
            return in.as_uint64(&u) ? ((*out = u), true) : false;
        case ConfigValueType::Double:
            return in.as_double(&d) ? ((*out = d), true) : false;
        case ConfigValueType::String:
            return in.as_string(&s) ? ((*out = std::move(s)), true) : false;
        case ConfigValueType::Bytes:
            return in.as_bytes(&bytes) ? ((*out = std::move(bytes)), true) : false;
    }
    return false;
}

bool validate_value_for_spec(const SectionKeySpec& spec, ConfigValue* const value) {
    if (value == nullptr) {
        return false;
    }
    if (value->type() != spec.default_value.type()) {
        return false;
    }
    if (spec.validator == nullptr) {
        return true;
    }
    return spec.validator(value);
}

ConfigValue effective_value_from_schema(const SectionKeySpec& key_spec, const std::unordered_map<std::string, ConfigValue>& loaded_values) {
    const auto it = loaded_values.find(key_spec.key);
    if (it != loaded_values.end()) {
        ConfigValue candidate = it->second;
        if (validate_value_for_spec(key_spec, &candidate)) {
            return candidate;
        }
    }
    ConfigValue fallback = key_spec.default_value;
    (void)validate_value_for_spec(key_spec, &fallback);
    return fallback;
}

bool value_matches_schema_default(const SectionKeySpec& spec, const ConfigValue& value) {
    return value == spec.default_value;
}

bool apply_value_to_snapshot(
    const SectionSchema& schema,
    std::unordered_map<std::string, ConfigValue>* const values,
    const std::string_view key,
    const ConfigValue& value,
    bool* const out_changed
) {
    if (values == nullptr || out_changed == nullptr) {
        return false;
    }
    const SectionKeySpec* spec = schema.find_key(key);
    if (spec == nullptr) {
        return false;
    }

    ConfigValue normalized = value;
    if (!validate_value_for_spec(*spec, &normalized)) {
        return false;
    }

    const auto it = values->find(spec->key);
    if (value_matches_schema_default(*spec, normalized)) {
        if (it == values->end()) {
            return true;
        }
        values->erase(it);
        *out_changed = true;
        return true;
    }

    if (it != values->end() && it->second == normalized) {
        return true;
    }
    values->insert_or_assign(spec->key, normalized);
    *out_changed = true;
    return true;
}

std::string make_section_file_name(const std::string_view section_name) {
    std::string path(section_name);
    path += ".cbor";
    return path;
}

}  // namespace

ConfigStore::ConfigStore(std::shared_ptr<IConfigBackend> backend) : backend_(std::move(backend)) {}

ConfigSectionView ConfigStore::open_section(const SectionSchema& schema) {
    return ConfigSectionView(this, get_or_create_section(schema));
}

bool ConfigStore::commit_all() {
    std::vector<std::shared_ptr<ConfigSectionState>> sections{};
    {
        std::lock_guard<SpinMutex> lock(sections_mutex_);
        sections.reserve(sections_.size());
        for (const auto& [_, section] : sections_) {
            sections.push_back(section);
        }
    }
    for (const auto& section : sections) {
        if (!commit_section_for_view(section)) {
            return false;
        }
    }
    return true;
}

std::shared_ptr<ConfigSectionState> ConfigStore::get_or_create_section(const SectionSchema& schema) {
    std::lock_guard<SpinMutex> lock(sections_mutex_);
    const auto it = sections_.find(schema.section_name());
    if (it != sections_.end()) {
        return it->second;
    }
    auto state = std::make_shared<ConfigSectionState>(schema);
    const std::string key = schema.section_name();
    sections_.emplace(key, state);
    return state;
}

bool ConfigStore::ensure_loaded_locked(ConfigSectionState* const section) {
    if (section == nullptr) {
        return false;
    }
    if (section->loaded) {
        return true;
    }
    if (backend_ == nullptr) {
        section->loaded = true;
        return true;
    }

    std::vector<uint8_t> bytes{};
    ConfigReadStatus status = ConfigReadStatus::Error;
    {
        std::lock_guard<SpinMutex> lock(backend_mutex_);
        status = backend_->read_file(section_file_name(section->schema.section_name()), &bytes);
    }

    if (status == ConfigReadStatus::NotFound) {
        section->loaded = true;
        return true;
    }
    if (status == ConfigReadStatus::Error) {
        section->loaded = true;
        return true;
    }

    prf::tinycbor_helpers::TextKeyedEntries parsed{};
    if (!prf::tinycbor_helpers::decode_text_keyed_map(bytes, &parsed, true)) {
        section->loaded_values.clear();
        section->dirty = true;
        section->loaded = true;
        return true;
    }

    section->loaded_values.clear();
    for (const auto& [key, scalar_value] : parsed) {
        const SectionKeySpec* spec = section->schema.find_key(key);
        if (spec == nullptr) {
            section->dirty = true;
            continue;
        }
        ConfigValue decoded_value{};
        if (!scalar_to_config_value(scalar_value, &decoded_value)) {
            section->dirty = true;
            continue;
        }
        ConfigValue normalized = decoded_value;
        if (!validate_value_for_spec(*spec, &normalized)) {
            section->dirty = true;
            continue;
        }
        if (normalized != decoded_value) {
            section->dirty = true;
        }
        if (value_matches_schema_default(*spec, normalized)) {
            section->dirty = true;
            continue;
        }
        section->loaded_values.insert_or_assign(key, normalized);
    }
    section->loaded = true;
    return true;
}

bool ConfigStore::get_effective_value_locked(
    ConfigSectionState* const section,
    const std::string_view key,
    ConfigValue* const out
) {
    if (section == nullptr || out == nullptr) {
        return false;
    }
    const SectionKeySpec* spec = section->schema.find_key(key);
    if (spec == nullptr) {
        return false;
    }
    *out = effective_value_from_schema(*spec, section->loaded_values);
    return true;
}

bool ConfigStore::set_value_locked(
    ConfigSectionState* const section,
    const std::string_view key,
    const ConfigValue& value
) {
    if (section == nullptr) {
        return false;
    }
    bool changed = false;
    if (!apply_value_to_snapshot(section->schema, &section->loaded_values, key, value, &changed)) {
        return false;
    }
    if (changed) {
        section->dirty = true;
    }
    return true;
}

bool write_section_snapshot_locked(
    const std::shared_ptr<IConfigBackend>& backend,
    SpinMutex* const backend_mutex,
    ConfigSectionState* const section,
    const std::unordered_map<std::string, ConfigValue>& values
) {
    if (backend_mutex == nullptr || section == nullptr) {
        return false;
    }
    if (backend == nullptr) {
        return false;
    }

    prf::tinycbor_helpers::TextKeyedEntries entries{};
    entries.reserve(values.size());
    for (const auto& key_spec : section->schema.key_specs()) {
        const auto it = values.find(key_spec.key);
        if (it == values.end()) {
            continue;
        }
        if (value_matches_schema_default(key_spec, it->second)) {
            // Loaded snapshots should already prune defaults, but keep commit
            // robust if one slips in from future schema/code changes.
            continue;
        }
        prf::tinycbor_helpers::ScalarValue scalar{};
        if (!config_value_to_scalar(it->second, &scalar)) {
            return false;
        }
        entries.emplace_back(key_spec.key, std::move(scalar));
    }

    bool wrote = false;
    {
        std::lock_guard<SpinMutex> lock(*backend_mutex);
        if (entries.empty()) {
            wrote = backend->remove_file(make_section_file_name(section->schema.section_name()));
        } else {
            std::sort(entries.begin(), entries.end(), [](const auto& lhs, const auto& rhs) { return lhs.first < rhs.first; });
            std::vector<uint8_t> bytes{};
            if (!prf::tinycbor_helpers::encode_text_keyed_map(entries, &bytes)) {
                return false;
            }
            wrote = backend->write_file_atomic(make_section_file_name(section->schema.section_name()), bytes);
        }
    }
    return wrote;
}

bool ConfigStore::commit_section_locked(ConfigSectionState* const section) {
    if (section == nullptr) {
        return false;
    }
    if (!section->dirty) {
        return true;
    }
    if (!write_section_snapshot_locked(backend_, &backend_mutex_, section, section->loaded_values)) {
        return false;
    }
    section->dirty = false;
    return true;
}

bool ConfigStore::get_value_for_view(
    const std::shared_ptr<ConfigSectionState>& section,
    const std::string_view key,
    ConfigValue* const out
) {
    if (!section) {
        return false;
    }
    std::lock_guard<SpinMutex> lock(section->mutex);
    if (!ensure_loaded_locked(section.get())) {
        return false;
    }
    return get_effective_value_locked(section.get(), key, out);
}

bool ConfigStore::set_value_for_view(
    const std::shared_ptr<ConfigSectionState>& section,
    const std::string_view key,
    const ConfigValue& value
) {
    if (!section) {
        return false;
    }
    std::lock_guard<SpinMutex> lock(section->mutex);
    if (!ensure_loaded_locked(section.get())) {
        return false;
    }
    return set_value_locked(section.get(), key, value);
}

bool ConfigStore::commit_section_for_view(const std::shared_ptr<ConfigSectionState>& section) {
    if (!section) {
        return false;
    }
    std::lock_guard<SpinMutex> lock(section->mutex);
    if (!ensure_loaded_locked(section.get())) {
        return false;
    }
    return commit_section_locked(section.get());
}

bool ConfigStore::apply_updates_for_view_atomically(
    const std::shared_ptr<ConfigSectionState>& section,
    const std::span<const ConfigSectionUpdate> updates,
    bool* const out_invalid_update
) {
    if (out_invalid_update != nullptr) {
        *out_invalid_update = false;
    }
    if (!section) {
        return false;
    }
    std::lock_guard<SpinMutex> lock(section->mutex);
    if (!ensure_loaded_locked(section.get())) {
        return false;
    }
    if (updates.empty()) {
        if (out_invalid_update != nullptr) {
            *out_invalid_update = true;
        }
        return false;
    }

    std::unordered_map<std::string, ConfigValue> staged_values = section->loaded_values;
    bool staged_dirty = section->dirty;
    for (const auto& update : updates) {
        bool changed = false;
        if (!apply_value_to_snapshot(section->schema, &staged_values, update.key, update.value, &changed)) {
            if (out_invalid_update != nullptr) {
                *out_invalid_update = true;
            }
            return false;
        }
        if (changed) {
            staged_dirty = true;
        }
    }

    if (staged_dirty && !write_section_snapshot_locked(backend_, &backend_mutex_, section.get(), staged_values)) {
        return false;
    }

    section->loaded_values = std::move(staged_values);
    section->dirty = false;
    return true;
}

std::string ConfigStore::section_file_name(const std::string_view section_name) {
    return make_section_file_name(section_name);
}

const char* ConfigSectionView::section_name() const {
    if (!section_) {
        return "";
    }
    return section_->schema.section_name().c_str();
}

std::span<const SectionKeySpec> ConfigSectionView::key_specs() const {
    if (!section_) {
        return std::span<const SectionKeySpec>{};
    }
    return std::span<const SectionKeySpec>(section_->schema.key_specs().data(), section_->schema.key_specs().size());
}

bool ConfigSectionView::get_value(const std::string_view key, ConfigValue* const out) const {
    if (!valid()) {
        return false;
    }
    return store_->get_value_for_view(section_, key, out);
}

bool ConfigSectionView::set_value(const std::string_view key, const ConfigValue& value) {
    if (!valid()) {
        return false;
    }
    return store_->set_value_for_view(section_, key, value);
}

bool ConfigSectionView::apply_updates_atomically(
    const std::span<const ConfigSectionUpdate> updates,
    bool* const out_invalid_update
) {
    if (!valid()) {
        return false;
    }
    return store_->apply_updates_for_view_atomically(section_, updates, out_invalid_update);
}

bool ConfigSectionView::get_bool(const std::string_view key, bool* const out) const {
    ConfigValue value{};
    if (!get_value(key, &value)) {
        return false;
    }
    return value.as_bool(out);
}

bool ConfigSectionView::get_int64(const std::string_view key, int64_t* const out) const {
    ConfigValue value{};
    if (!get_value(key, &value)) {
        return false;
    }
    return value.as_int64(out);
}

bool ConfigSectionView::get_uint64(const std::string_view key, uint64_t* const out) const {
    ConfigValue value{};
    if (!get_value(key, &value)) {
        return false;
    }
    return value.as_uint64(out);
}

bool ConfigSectionView::get_double(const std::string_view key, double* const out) const {
    ConfigValue value{};
    if (!get_value(key, &value)) {
        return false;
    }
    return value.as_double(out);
}

bool ConfigSectionView::get_string(const std::string_view key, std::string* const out) const {
    ConfigValue value{};
    if (!get_value(key, &value)) {
        return false;
    }
    return value.as_string(out);
}

bool ConfigSectionView::get_bytes(const std::string_view key, std::vector<uint8_t>* const out) const {
    ConfigValue value{};
    if (!get_value(key, &value)) {
        return false;
    }
    return value.as_bytes(out);
}

bool ConfigSectionView::set_bool(const std::string_view key, const bool value) {
    return set_value(key, ConfigValue(value));
}

bool ConfigSectionView::set_int64(const std::string_view key, const int64_t value) {
    return set_value(key, ConfigValue(value));
}

bool ConfigSectionView::set_uint64(const std::string_view key, const uint64_t value) {
    return set_value(key, ConfigValue(value));
}

bool ConfigSectionView::set_double(const std::string_view key, const double value) {
    return set_value(key, ConfigValue(value));
}

bool ConfigSectionView::set_string(const std::string_view key, std::string value) {
    return set_value(key, ConfigValue(std::move(value)));
}

bool ConfigSectionView::set_bytes(const std::string_view key, std::vector<uint8_t> value) {
    return set_value(key, ConfigValue(std::move(value)));
}

bool ConfigSectionView::commit() {
    if (!valid()) {
        return false;
    }
    return store_->commit_section_for_view(section_);
}

}  // namespace prf::config
