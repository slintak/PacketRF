#pragma once

namespace prf::net {

/// Generic task runner that services USB CDC backend used by PPPoS.
class PpposServiceTaskRunner final {
public:
    /// Runs PPPoS USB backend service loop forever.
    ///
    /// This loop periodically services CDC transport regardless of current link
    /// state so PPP RX/TX path stays responsive. This method never returns.
    [[noreturn]] void run();
};

}  // namespace prf::net
