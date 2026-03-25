#pragma once

#include <array>
#include <cstddef>
#include <span>
#include <string_view>

#include "net/eth/netif.hpp"

namespace prf::net {

/// One runtime binding between interface name and `EthNetifRuntime` instance.
struct EthernetLikeRuntimeBinding final {
    std::string_view iface_name{};
    eth::EthNetifRuntime* runtime = nullptr;
};

/// Owned runtime-registry entry with bounded interface-name storage.
struct EthernetLikeRuntimeRecord final {
    std::array<char, 16> iface_name{};
    size_t iface_name_len = 0u;
    eth::EthNetifRuntime* runtime = nullptr;
};

/**
 * \brief Builds validated runtime registry records from external bindings.
 *
 * The function copies interface names into fixed-size owned storage so the
 * registry remains valid even when caller-side strings are temporary.
 * Validation rejects:
 * - empty names,
 * - names that exceed fixed storage,
 * - duplicated interface names,
 * - null runtime pointers.
 *
 * \param bindings Input runtime bindings.
 * \param out_records Output bounded records.
 * \param out_count Number of written records.
 * \return `true` when the entire input set is valid and fits into outputs.
 */
bool build_ethernet_like_runtime_registry(
    std::span<const EthernetLikeRuntimeBinding> bindings,
    std::span<EthernetLikeRuntimeRecord> out_records,
    size_t* out_count
);

}  // namespace prf::net
