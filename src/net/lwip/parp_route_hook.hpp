#pragma once

#include <cstddef>

#include "net/parp/resolver.hpp"

namespace prf::net::lwip {

/// Publishes whole PARP route policy snapshot to lwIP hook runtime storage.
void publish_parp_route_policy(const parp::ParpRoutePolicySnapshot& snapshot);

/// Clears active PARP route policy and forces fail-closed hook behavior.
void clear_parp_route_policy();

}  // namespace prf::net::lwip
