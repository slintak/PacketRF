#pragma once

#include <string>
#include <utility>

#include "config/config_store.hpp"

namespace prf::config {

/// Typed facade over `ConfigSectionView`.
/// Keeps call sites clean by exposing strongly typed `get<Key>()` and `set<Key>()`
/// where keys come from one section definition table.
template <typename Definition>
class TypedConfigSection final {
public:
    /// Binds facade to an already opened raw view.
    explicit TypedConfigSection(ConfigSectionView view) : view_(std::move(view)) {}

    /// Opens section by name using `Definition::schema(name)`.
    static TypedConfigSection open(ConfigStore& store, std::string section_name) {
        return TypedConfigSection(store.open_section(Definition::schema(std::move(section_name))));
    }

    /// Returns `true` when underlying raw view is valid.
    bool valid() const { return view_.valid(); }

    /// Reads one typed key defined by section schema.
    template <typename Key>
    bool get(typename Key::value_type* const out) const {
        return view_.template get<Key>(out);
    }

    /// Reads one typed key and returns effective value.
    /// Missing persisted values automatically fall back to key default.
    /// Invalid key/type also returns key default.
    template <typename Key>
    typename Key::value_type get() const {
        typename Key::value_type value = Key::default_value();
        (void)view_.template get<Key>(&value);
        return value;
    }

    /// Writes one typed key defined by section schema.
    template <typename Key>
    bool set(const typename Key::value_type& value) {
        return view_.template set<Key>(value);
    }

    /// Persists section if dirty.
    bool commit() { return view_.commit(); }

    /// Returns underlying raw view for advanced access.
    const ConfigSectionView& raw_view() const { return view_; }
    /// Returns mutable underlying raw view for advanced access.
    ConfigSectionView& raw_view() { return view_; }

private:
    ConfigSectionView view_{};
};

}  // namespace prf::config
