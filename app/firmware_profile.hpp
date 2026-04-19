#pragma once

#include <array>
#include <cstdint>
#include <span>

#include "FreeRTOS.h"
#include "task_descriptor.hpp"

namespace app::runtime::profile {

enum class RadioKind : uint8_t {
    None = 0,
    Npr = 1,
};

inline constexpr const char* kProfileName = "default_npr_usb_eth";

inline constexpr bool kEnableRadio1 = (APP_ENABLE_RADIO1 != 0);
inline constexpr bool kEnableRadio2 = (APP_ENABLE_RADIO2 != 0);
inline constexpr RadioKind kRadio1Kind = RadioKind::Npr;
inline constexpr RadioKind kRadio2Kind = RadioKind::None;

inline constexpr bool kEnableUsbNcm = (NET_ENABLE_USB_NCM != 0);
inline constexpr bool kEnableW5500 = (NET_ENABLE_W5500 != 0);
inline constexpr bool kEnablePppos = (NET_ENABLE_PPPOS != 0);
inline constexpr bool kHasBootstrapLeds = (APP_HAS_BOOTSTRAP_LEDS != 0);

inline constexpr const char* kNpr1SectionName = "npr1";
inline constexpr const char* kEthSectionName = "et1";
inline constexpr const char* kUsbSectionName = "us0";
inline constexpr const char* kPppSectionName = "ppp1";
inline constexpr const char* kRoutingSectionName = "routing1";
inline constexpr std::array<const char*, 4> kPoolSectionNames{{"pool1", "pool2", "pool3", "pool4"}};
inline constexpr std::array<const char*, 4> kDhcpServerSectionNames{{"dhcps1", "dhcps2", "dhcps3", "dhcps4"}};

inline constexpr configSTACK_DEPTH_TYPE kSystemTaskStackWords = 1536;
inline constexpr configSTACK_DEPTH_TYPE kNetworkTaskStackWords = 3072;
inline constexpr configSTACK_DEPTH_TYPE kControlTaskStackWords = 1536;
inline constexpr configSTACK_DEPTH_TYPE kCoapTaskStackWords = 1024;
inline constexpr configSTACK_DEPTH_TYPE kRadio1TaskStackWords = 7168;

inline constexpr size_t kMaxRuntimeTasks = 6u;

constexpr bool radio_slot_supported(const bool enabled, const RadioKind kind) {
    return !enabled || kind == RadioKind::Npr;
}

static_assert(kEnableRadio1, "APP_ENABLE_RADIO1 must stay enabled in current clean runtime rewrite.");
static_assert(
    radio_slot_supported(kEnableRadio1, kRadio1Kind),
    "APP_RADIO1 kind is unsupported by current runtime."
);
static_assert(
    radio_slot_supported(kEnableRadio2, kRadio2Kind),
    "APP_RADIO2 kind is unsupported by current runtime."
);

}  // namespace app::runtime::profile
