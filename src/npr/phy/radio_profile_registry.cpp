#include "npr/phy/radio_profile_registry.hpp"

#include <array>

#include "npr/si4463_config/SI4463_config_11.h"
#include "npr/si4463_config/SI4463_config_12.h"
#include "npr/si4463_config/SI4463_config_13.h"
#include "npr/si4463_config/SI4463_config_14.h"
#include "npr/si4463_config/SI4463_config_20.h"
#include "npr/si4463_config/SI4463_config_21.h"
#include "npr/si4463_config/SI4463_config_22.h"
#include "npr/si4463_config/SI4463_config_23.h"
#include "npr/si4463_config/SI4463_config_24.h"

namespace {

using npr::rf::ModulationClass;
using npr::rf::RadioProfile;

constexpr uint32_t kInterslotMarginUs = 300;
constexpr uint32_t kTxRxMarginUs = 1300;
constexpr uint32_t kTaMarginUs = 2000;
constexpr uint32_t kTxFirstFrameExtraUs = 700;

constexpr uint32_t approx_symbol_rate_bps(const uint32_t approx_byte_duration_us) {
    return (approx_byte_duration_us == 0) ? 0 : (8'000'000u / approx_byte_duration_us);
}

static const uint8_t kSi4463Config11[] = RADIO_CONFIGURATION_DATA_ARRAY_11;
static const uint8_t kSi4463Config12[] = RADIO_CONFIGURATION_DATA_ARRAY_12;
static const uint8_t kSi4463Config13[] = RADIO_CONFIGURATION_DATA_ARRAY_13;
static const uint8_t kSi4463Config14[] = RADIO_CONFIGURATION_DATA_ARRAY_14;
static const uint8_t kSi4463Config20[] = RADIO_CONFIGURATION_DATA_ARRAY_20;
static const uint8_t kSi4463Config21[] = RADIO_CONFIGURATION_DATA_ARRAY_21;
static const uint8_t kSi4463Config22[] = RADIO_CONFIGURATION_DATA_ARRAY_22;
static const uint8_t kSi4463Config23[] = RADIO_CONFIGURATION_DATA_ARRAY_23;
static const uint8_t kSi4463Config24[] = RADIO_CONFIGURATION_DATA_ARRAY_24;

constexpr std::array<RadioProfile, 9> kProfiles{{
    {
        11,
        "11",
        ModulationClass::Gfsk,
        approx_symbol_rate_bps(80),
        537000,
        4296000,
        30250,
        11700,
        kInterslotMarginUs,
        25,
        16,
        kTxRxMarginUs,
        kTaMarginUs,
        80,
        1650,
        kTxFirstFrameExtraUs,
        2473,
        kSi4463Config11,
        sizeof(kSi4463Config11),
    },
    {
        12,
        "12",
        ModulationClass::Gfsk,
        approx_symbol_rate_bps(45),
        312000,
        2496000,
        17300,
        7150,
        kInterslotMarginUs,
        32,
        16,
        kTxRxMarginUs,
        kTaMarginUs,
        45,
        1030,
        kTxFirstFrameExtraUs,
        1765,
        kSi4463Config12,
        sizeof(kSi4463Config12),
    },
    {
        13,
        "13",
        ModulationClass::Gfsk,
        approx_symbol_rate_bps(27),
        197000,
        1576000,
        10720,
        4540,
        kInterslotMarginUs,
        42,
        16,
        kTxRxMarginUs,
        kTaMarginUs,
        27,
        590,
        kTxFirstFrameExtraUs,
        1400,
        kSi4463Config13,
        sizeof(kSi4463Config13),
    },
    {
        14,
        "14",
        ModulationClass::Gfsk,
        approx_symbol_rate_bps(16),
        130000,
        1040000,
        6840,
        3130,
        kInterslotMarginUs,
        60,
        16,
        kTxRxMarginUs,
        kTaMarginUs,
        16,
        400,
        kTxFirstFrameExtraUs,
        1206,
        kSi4463Config14,
        sizeof(kSi4463Config14),
    },
    {
        20,
        "20",
        ModulationClass::Gfsk,
        approx_symbol_rate_bps(80),
        560000,
        4480000,
        31600,
        12700,
        kInterslotMarginUs,
        20,
        16,
        kTxRxMarginUs,
        kTaMarginUs,
        80,
        2670,
        kTxFirstFrameExtraUs,
        3751,
        kSi4463Config20,
        sizeof(kSi4463Config20),
    },
    {
        21,
        "21",
        ModulationClass::Gfsk,
        approx_symbol_rate_bps(30),
        294500,
        2356000,
        16300,
        7050,
        kInterslotMarginUs,
        25,
        16,
        kTxRxMarginUs,
        kTaMarginUs,
        30,
        1550,
        kTxFirstFrameExtraUs,
        2370,
        kSi4463Config21,
        sizeof(kSi4463Config21),
    },
    {
        22,
        "22",
        ModulationClass::Gfsk,
        approx_symbol_rate_bps(23),
        176000,
        1408000,
        9480,
        4330,
        kInterslotMarginUs,
        32,
        16,
        kTxRxMarginUs,
        kTaMarginUs,
        23,
        890,
        kTxFirstFrameExtraUs,
        1708,
        kSi4463Config22,
        sizeof(kSi4463Config22),
    },
    {
        23,
        "23",
        ModulationClass::Gfsk,
        approx_symbol_rate_bps(14),
        117000,
        936000,
        6090,
        3000,
        kInterslotMarginUs,
        42,
        16,
        kTxRxMarginUs,
        kTaMarginUs,
        14,
        570,
        kTxFirstFrameExtraUs,
        1365,
        kSi4463Config23,
        sizeof(kSi4463Config23),
    },
    {
        24,
        "24",
        ModulationClass::Gfsk,
        approx_symbol_rate_bps(8),
        81300,
        650400,
        4060,
        2210,
        kInterslotMarginUs,
        60,
        16,
        kTxRxMarginUs,
        kTaMarginUs,
        8,
        390,
        kTxFirstFrameExtraUs,
        1188,
        kSi4463Config24,
        sizeof(kSi4463Config24),
    },
}};

}  // namespace

namespace npr::rf {

const RadioProfile* RadioProfileRegistry::find(const uint8_t modulation_id) {
    for (const auto& profile : kProfiles) {
        if (profile.modulation_id == modulation_id) {
            return &profile;
        }
    }
    return nullptr;
}

const RadioProfile& RadioProfileRegistry::default_profile() {
    // 24 is mandatory in the target deployment.
    return kProfiles.back();
}

const RadioProfile* RadioProfileRegistry::profiles(size_t* count) {
    if (count != nullptr) {
        *count = kProfiles.size();
    }
    return kProfiles.data();
}

}  // namespace npr::rf
