/*
 * UART.CZ RF Baseboard Rev A (RP2350B)
 * Pin mapping source: rf-baseboard-revA.pdf
 */

#ifndef _BOARDS_UARTCZ_RF_BASEBOARD_REVA_H
#define _BOARDS_UARTCZ_RF_BASEBOARD_REVA_H

pico_board_cmake_set(PICO_PLATFORM, rp2350)

// For board detection
#define UARTCZ_RF_BASEBOARD_REVA 1
#define PRF_PIN_UNUSED 0xffffffffu

// --- RP2350 VARIANT ---
// RP2350B package (48 GPIO)
#ifndef PICO_RP2350A
#define PICO_RP2350A 0
#endif

// --- LED ---
#ifndef PICO_DEFAULT_LED_PIN
#define PICO_DEFAULT_LED_PIN 11
#endif

// --- UART ---
#ifndef PICO_DEFAULT_UART
#define PICO_DEFAULT_UART 0
#endif
#ifndef PICO_DEFAULT_UART_TX_PIN
#define PICO_DEFAULT_UART_TX_PIN 12
#endif
#ifndef PICO_DEFAULT_UART_RX_PIN
#define PICO_DEFAULT_UART_RX_PIN 13
#endif

// --- I2C (shared radio bus) ---
#ifndef PICO_DEFAULT_I2C
#define PICO_DEFAULT_I2C 0
#endif
#ifndef PICO_DEFAULT_I2C_SDA_PIN
#define PICO_DEFAULT_I2C_SDA_PIN 30
#endif
#ifndef PICO_DEFAULT_I2C_SCL_PIN
#define PICO_DEFAULT_I2C_SCL_PIN 31
#endif

// --- SPI (shared radio bus) ---
#ifndef PICO_DEFAULT_SPI
#define PICO_DEFAULT_SPI 0
#endif
#ifndef PICO_DEFAULT_SPI_SCK_PIN
#define PICO_DEFAULT_SPI_SCK_PIN 6
#endif
#ifndef PICO_DEFAULT_SPI_TX_PIN
#define PICO_DEFAULT_SPI_TX_PIN 3
#endif
#ifndef PICO_DEFAULT_SPI_RX_PIN
#define PICO_DEFAULT_SPI_RX_PIN 4
#endif
#ifndef PICO_DEFAULT_SPI_CSN_PIN
#define PICO_DEFAULT_SPI_CSN_PIN 5
#endif

// --- PacketRF custom pins from rf-baseboard-revA ---
#define PRF_LED_TX_PIN 8
#define PRF_LED_RX_PIN 9
#define PRF_LED_CON_PIN 10
#define PRF_LED_STAT_PIN 11

#define PRF_RADIO_SPI_MOSI_PIN 3
#define PRF_RADIO_SPI_MISO_PIN 4
#define PRF_RADIO_SPI_SCK_PIN 6
#define PRF_RADIO1_CS_PIN 5
#define PRF_RADIO2_CS_PIN 7

#define PRF_RADIO1_GPIO0_PIN 33
#define PRF_RADIO1_GPIO1_PIN 34
#define PRF_RADIO1_GPIO2_PIN 35
#define PRF_RADIO2_GPIO0_PIN 17
#define PRF_RADIO2_GPIO1_PIN 18
#define PRF_RADIO2_GPIO2_PIN 19

// Default control mapping for radio slot 1; can be overridden per board spin.
#define PRF_RADIO1_NIRQ_PIN PRF_RADIO1_GPIO2_PIN
#define PRF_RADIO1_SDN_PIN PRF_PIN_UNUSED

#define PRF_RADIO1_I2S_WD_PIN 36
#define PRF_RADIO1_I2S_SCK_PIN 37
#define PRF_RADIO1_I2S_DOUT_PIN 38
#define PRF_RADIO1_I2S_DIN_PIN 39
#define PRF_RADIO2_I2S_WD_PIN 20
#define PRF_RADIO2_I2S_SCK_PIN 21
#define PRF_RADIO2_I2S_DOUT_PIN 22
#define PRF_RADIO2_I2S_DIN_PIN 23

#define PRF_I2C_SDA_PIN 30
#define PRF_I2C_SCL_PIN 31

// W5500 signals are routed to ADC-capable GPIO bank on RP2350B.
#define PRF_W5500_MOSI_PIN 43
#define PRF_W5500_MISO_PIN 44
#define PRF_W5500_SCK_PIN 46
#define PRF_W5500_CS_PIN 45
#define PRF_W5500_INT_PIN 42
#define PRF_W5500_RST_PIN 47
#define PRF_W5500_SPI_CONTROLLER 1

// --- FLASH ---
#define PICO_BOOT_STAGE2_CHOOSE_W25Q080 1

#ifndef PICO_FLASH_SPI_CLKDIV
#define PICO_FLASH_SPI_CLKDIV 2
#endif

pico_board_cmake_set_default(PICO_FLASH_SIZE_BYTES, (16 * 1024 * 1024))
#ifndef PICO_FLASH_SIZE_BYTES
#define PICO_FLASH_SIZE_BYTES (16 * 1024 * 1024)
#endif

pico_board_cmake_set_default(PICO_RP2350_A2_SUPPORTED, 1)
#ifndef PICO_RP2350_A2_SUPPORTED
#define PICO_RP2350_A2_SUPPORTED 1
#endif

#endif
