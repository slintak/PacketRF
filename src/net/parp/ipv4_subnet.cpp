#include "net/parp/ipv4_subnet.hpp"

namespace prf::net::parp {

bool ipv4_is_in_subnet(const uint32_t ip_be, const uint32_t network_ip_be, const uint32_t subnet_mask_be) {
    return (ip_be & subnet_mask_be) == (network_ip_be & subnet_mask_be);
}

}  // namespace prf::net::parp

