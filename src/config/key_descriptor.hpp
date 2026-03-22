#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "config/config_value.hpp"
#include "config/section_schema.hpp"

namespace prf::config {

template <typename Key, typename = void>
struct is_key_descriptor : std::false_type {};

template <typename Key>
struct is_key_descriptor<
    Key,
    std::void_t<typename Key::value_type, decltype(Key::name()), decltype(Key::default_value())>
> : std::true_type {};

template <typename Key>
inline constexpr bool is_key_descriptor_v = is_key_descriptor<Key>::value;

template <typename Key>
inline ConfigValueValidator key_validator() {
    if constexpr (requires { Key::validator(); }) {
        return Key::validator();
    } else {
        return nullptr;
    }
}

template <typename Key>
inline SectionKeySpec make_key_spec() {
    static_assert(
        is_key_descriptor_v<Key>,
        "Key descriptor must define value_type, name(), and default_value()."
    );
    return SectionKeySpec{std::string(Key::name()), ConfigValue(Key::default_value()), key_validator<Key>()};
}

template <typename... Keys>
inline std::vector<SectionKeySpec> make_key_specs() {
    std::vector<SectionKeySpec> keys{};
    keys.reserve(sizeof...(Keys));
    (keys.push_back(make_key_spec<Keys>()), ...);
    return keys;
}

template <typename Tuple, std::size_t... I>
inline std::vector<SectionKeySpec> make_key_specs_from_tuple_impl(std::index_sequence<I...>) {
    return make_key_specs<std::tuple_element_t<I, Tuple>...>();
}

template <typename Tuple>
inline std::vector<SectionKeySpec> make_key_specs_from_tuple() {
    return make_key_specs_from_tuple_impl<Tuple>(std::make_index_sequence<std::tuple_size_v<Tuple>>{});
}

}  // namespace prf::config

#define CONFIG_DEFINE_KEY_STRUCT(Name, KeyName, Type, DefaultExpr)              \
    struct Name final {                                                          \
        using value_type = Type;                                                 \
        static constexpr std::string_view name() { return KeyName; }             \
        static value_type default_value() { return (DefaultExpr); }              \
        static ::prf::config::ConfigValueValidator validator() { return nullptr; } \
    };

#define CONFIG_DEFINE_KEY_STRUCT_VALIDATED(Name, KeyName, Type, DefaultExpr, ValidatorExpr) \
    struct Name final {                                                                        \
        using value_type = Type;                                                               \
        static constexpr std::string_view name() { return KeyName; }                           \
        static value_type default_value() { return (DefaultExpr); }                            \
        static ::prf::config::ConfigValueValidator validator() { return (ValidatorExpr); }     \
    };

#define CONFIG_APPEND_KEY_SPEC(Name, KeyName, Type, DefaultExpr) \
    keys.push_back(::prf::config::make_key_spec<Name>());

#define CONFIG_APPEND_KEY_SPEC_VALIDATED(Name, KeyName, Type, DefaultExpr, ValidatorExpr) \
    keys.push_back(::prf::config::make_key_spec<Name>());
