#include <array>
#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "control/default_commands.hpp"
#include "control/errors.hpp"
#include "control/exchange_service.hpp"
#include "control/limits.hpp"
#include "control/tests/control_test_support.hpp"
#include "tinycbor_test_utils.hpp"

namespace {

std::atomic<bool> g_track_allocations{false};
std::atomic<size_t> g_allocation_count{0u};

void* allocate_or_throw(const std::size_t size) {
    void* const ptr = std::malloc(size == 0u ? 1u : size);
    if (ptr == nullptr) {
        throw std::bad_alloc();
    }
    if (g_track_allocations.load(std::memory_order_relaxed)) {
        g_allocation_count.fetch_add(1u, std::memory_order_relaxed);
    }
    return ptr;
}

class ScopedAllocationCounter final {
public:
    ScopedAllocationCounter() {
        g_allocation_count.store(0u, std::memory_order_relaxed);
        g_track_allocations.store(true, std::memory_order_relaxed);
    }

    ~ScopedAllocationCounter() {
        g_track_allocations.store(false, std::memory_order_relaxed);
    }

    size_t count() const {
        return g_allocation_count.load(std::memory_order_relaxed);
    }
};

class MinimalStatusSource final : public prf::control::ISystemStatusSource {
public:
    size_t system_view_field_count(prf::control::SystemView view) const override {
        return view == prf::control::SystemView::Status ? 2u : 0u;
    }

    bool append_system_view(prf::control::SystemView view, prf::control::ResponseWriter* const out) const override {
        if (view != prf::control::SystemView::Status) {
            return false;
        }
        return out != nullptr &&
            out->wire_add_key_text("uptime_ms") && out->wire_add_u64(1234u) &&
            out->wire_add_key_text("task_count") && out->wire_add_u64(2u);
    }
};

std::vector<uint8_t> encode_control_request(const std::string_view command_path) {
    std::vector<uint8_t> payload{};
    REQUIRE(prf::test::encode_control_request_payload(command_path, {}, &payload));
    return payload;
}

struct DispatchResult final {
    size_t alloc_count = 0u;
    bool dispatched = false;
    bool response_ok = false;
    const char* error_code = nullptr;
};

DispatchResult dispatch_with_allocation_count(prf::control::ExchangeService* const service, const std::string_view path) {
    REQUIRE(service != nullptr);
    const std::vector<uint8_t> payload = encode_control_request(path);

    prf::control::ExchangeResponse response{};
    std::array<uint8_t, prf::control::kControlMaxWireBytes> rx_scratch{};
    std::array<uint8_t, prf::control::kControlMaxWireBytes> tx_buffer{};

    DispatchResult result{};
    {
        const ScopedAllocationCounter scope{};
        result.dispatched = service->dispatch(
            prf::control::ExchangeRequest{
                .payload = payload,
                .has_content_format = true,
                .content_format = 60u,
            },
            prf::control::ExchangeBuffers{
                .rx_scratch = std::span<uint8_t>(rx_scratch),
                .tx_buffer = std::span<uint8_t>(tx_buffer),
            },
            &response
        );
        result.alloc_count = scope.count();
    }
    result.response_ok = response.ok;
    result.error_code = response.error_code;
    return result;
}

}  // namespace

void* operator new(const std::size_t size) {
    return allocate_or_throw(size);
}

void* operator new[](const std::size_t size) {
    return allocate_or_throw(size);
}

void operator delete(void* const ptr) noexcept {
    std::free(ptr);
}

void operator delete[](void* const ptr) noexcept {
    std::free(ptr);
}

void operator delete(void* const ptr, const std::size_t) noexcept {
    std::free(ptr);
}

void operator delete[](void* const ptr, const std::size_t) noexcept {
    std::free(ptr);
}

void* operator new(const std::size_t size, const std::nothrow_t&) noexcept {
    try {
        return allocate_or_throw(size);
    } catch (...) {
        return nullptr;
    }
}

void* operator new[](const std::size_t size, const std::nothrow_t&) noexcept {
    try {
        return allocate_or_throw(size);
    } catch (...) {
        return nullptr;
    }
}

void operator delete(void* const ptr, const std::nothrow_t&) noexcept {
    std::free(ptr);
}

void operator delete[](void* const ptr, const std::nothrow_t&) noexcept {
    std::free(ptr);
}

TEST_CASE("control.heap_guard.dispatch_tools_healthcheck_uses_zero_heap_allocations") {
    prf::control::test::FakeClock clock(1700001234u);
    prf::control::test::FakeDeviceIdentity device{};
    prf::control::ExchangeService service(clock, device);
    const auto commands = prf::control::make_default_commands();
    service.set_commands(std::span<const prf::control::CommandDescriptor>(commands.data(), commands.size()));

    const DispatchResult result = dispatch_with_allocation_count(&service, "/system/healthcheck");
    REQUIRE(result.dispatched);
    REQUIRE(result.response_ok);
    CHECK(result.alloc_count == 0u);
}

TEST_CASE("control.heap_guard.dispatch_system_status_uses_zero_heap_allocations") {
    prf::control::test::FakeClock clock(1700001234u);
    prf::control::test::FakeDeviceIdentity device{};
    MinimalStatusSource status_source{};
    prf::control::ExchangeService service(clock, device);
    const auto commands = prf::control::make_default_commands();
    service.set_commands(std::span<const prf::control::CommandDescriptor>(commands.data(), commands.size()));
    service.set_system_status_source(&status_source);

    const DispatchResult result = dispatch_with_allocation_count(&service, "/system/status");
    REQUIRE(result.dispatched);
    CHECK(result.alloc_count == 0u);
    if (!result.response_ok) {
        REQUIRE(result.error_code != nullptr);
        CHECK(std::string_view(result.error_code) == prf::control::to_string(prf::control::ErrorCode::ServiceUnavailable));
    }
}

TEST_CASE("control.heap_guard.dispatch_schema_uses_zero_heap_allocations") {
    prf::control::test::FakeClock clock(1700001234u);
    prf::control::test::FakeDeviceIdentity device{};
    prf::control::ExchangeService service(clock, device);
    const auto commands = prf::control::make_default_commands();
    service.set_commands(std::span<const prf::control::CommandDescriptor>(commands.data(), commands.size()));

    const DispatchResult result = dispatch_with_allocation_count(&service, "/schema");
    REQUIRE(result.dispatched);
    REQUIRE(result.response_ok);
    CHECK(result.alloc_count == 0u);
}
