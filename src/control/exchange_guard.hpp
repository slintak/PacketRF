#pragma once

#include <atomic>

namespace prf::control {

/// RAII guard representing ownership of the single in-flight exchange lock.
class ExchangeGuard final {
public:
    ExchangeGuard() = default;

    explicit ExchangeGuard(std::atomic_bool* const state) : state_(state) {}

    ExchangeGuard(const ExchangeGuard&) = delete;
    ExchangeGuard& operator=(const ExchangeGuard&) = delete;

    ExchangeGuard(ExchangeGuard&& other) noexcept : state_(other.state_) {
        other.state_ = nullptr;
    }

    ExchangeGuard& operator=(ExchangeGuard&& other) noexcept {
        if (this == &other) {
            return *this;
        }
        release();
        state_ = other.state_;
        other.state_ = nullptr;
        return *this;
    }

    ~ExchangeGuard() {
        release();
    }

    /// Returns true when this guard currently owns the global exchange lock.
    bool owns_lock() const {
        return state_ != nullptr;
    }

private:
    void release() {
        if (state_ != nullptr) {
            state_->store(false);
            state_ = nullptr;
        }
    }

    std::atomic_bool* state_ = nullptr;
};

/// Attempts to acquire process-global single-flight exchange lock.
///
/// Returns an empty guard when lock is already held by another request.
inline ExchangeGuard try_acquire_exchange_guard() {
    static std::atomic_bool busy = false;
    bool expected = false;
    if (!busy.compare_exchange_strong(expected, true)) {
        return ExchangeGuard{};
    }
    return ExchangeGuard(&busy);
}

}  // namespace prf::control
