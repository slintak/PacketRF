#include "net/network_runtime_registry.hpp"

#include <algorithm>
#include <string_view>

namespace prf::net {

bool build_ethernet_like_runtime_registry(
    const std::span<const EthernetLikeRuntimeBinding> bindings,
    const std::span<EthernetLikeRuntimeRecord> out_records,
    size_t* const out_count
) {
    if (out_count == nullptr) {
        return false;
    }
    *out_count = 0u;
    if (bindings.size() > out_records.size()) {
        return false;
    }

    for (size_t i = 0; i < bindings.size(); ++i) {
        const auto name = bindings[i].iface_name;
        if (bindings[i].runtime == nullptr || name.empty() || name.size() >= out_records[i].iface_name.size()) {
            return false;
        }
        for (size_t j = 0; j < i; ++j) {
            if (std::string_view(bindings[j].iface_name) == std::string_view(name)) {
                return false;
            }
        }
        auto& record = out_records[i];
        std::fill(record.iface_name.begin(), record.iface_name.end(), '\0');
        std::copy(name.begin(), name.end(), record.iface_name.begin());
        record.iface_name_len = name.size();
        record.runtime = bindings[i].runtime;
    }
    *out_count = bindings.size();
    return true;
}

}  // namespace prf::net
