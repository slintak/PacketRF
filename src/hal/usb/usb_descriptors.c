#include "pico/stdio_usb.h"
#include "pico/stdio_usb/reset_interface.h"
#include "pico/unique_id.h"
#include "device/usbd.h"
#include "class/net/net_device.h"

#if NET_ENABLE_USB_NCM
extern const char* packetrf_usb_ncm_mac_string(void);
#endif

#if PICO_STDIO_USB_USE_DEFAULT_DESCRIPTORS
#error "Custom dual CDC descriptors require PICO_STDIO_USB_USE_DEFAULT_DESCRIPTORS=0"
#endif

#ifndef USBD_VID
#define USBD_VID (0x2E8A)
#endif

#ifndef USBD_PID
#define USBD_PID (0x0009)
#endif

#ifndef USBD_MANUFACTURER
#define USBD_MANUFACTURER "PacketRF"
#endif

#ifndef USBD_PRODUCT
#define USBD_PRODUCT "PacketRF"
#endif

#define TUD_RPI_RESET_DESC_LEN (9)

#if NET_ENABLE_USB_NCM
    #if !PICO_STDIO_USB_ENABLE_RESET_VIA_VENDOR_INTERFACE
        #define USBD_DESC_LEN (TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN + TUD_CDC_NCM_DESC_LEN)
    #else
        #define USBD_DESC_LEN (TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN + TUD_CDC_NCM_DESC_LEN + TUD_RPI_RESET_DESC_LEN)
    #endif
#else
    #if !PICO_STDIO_USB_ENABLE_RESET_VIA_VENDOR_INTERFACE
        #define USBD_DESC_LEN (TUD_CONFIG_DESC_LEN + (2 * TUD_CDC_DESC_LEN))
    #else
        #define USBD_DESC_LEN (TUD_CONFIG_DESC_LEN + (2 * TUD_CDC_DESC_LEN) + TUD_RPI_RESET_DESC_LEN)
    #endif
#endif

#if !PICO_STDIO_USB_DEVICE_SELF_POWERED
#define USBD_CONFIGURATION_DESCRIPTOR_ATTRIBUTE (0)
#define USBD_MAX_POWER_MA (250)
#else
#define USBD_CONFIGURATION_DESCRIPTOR_ATTRIBUTE TUSB_DESC_CONFIG_ATT_SELF_POWERED
#define USBD_MAX_POWER_MA (1)
#endif

#define USBD_ITF_CDC_DEBUG (0)
#if NET_ENABLE_USB_NCM
    #define USBD_ITF_CDC_NCM (2)
    #if !PICO_STDIO_USB_ENABLE_RESET_VIA_VENDOR_INTERFACE
        #define USBD_ITF_MAX (4)
    #else
        #define USBD_ITF_RPI_RESET (4)
        #define USBD_ITF_MAX (5)
    #endif
#else
    #define USBD_ITF_CDC_PPP (2)
#if !PICO_STDIO_USB_ENABLE_RESET_VIA_VENDOR_INTERFACE
    #define USBD_ITF_MAX (4)
#else
    #define USBD_ITF_RPI_RESET (4)
    #define USBD_ITF_MAX (5)
#endif
#endif

#define USBD_CDC_DEBUG_EP_CMD (0x81)
#define USBD_CDC_DEBUG_EP_OUT (0x02)
#define USBD_CDC_DEBUG_EP_IN (0x82)

#if NET_ENABLE_USB_NCM
    #define USBD_CDC_NCM_EP_NOTIF (0x83)
    #define USBD_CDC_NCM_EP_OUT (0x04)
    #define USBD_CDC_NCM_EP_IN (0x84)
#else
#define USBD_CDC_PPP_EP_CMD (0x83)
#define USBD_CDC_PPP_EP_OUT (0x04)
#define USBD_CDC_PPP_EP_IN (0x84)
#endif

#define USBD_CDC_CMD_MAX_SIZE (8)
#define USBD_CDC_IN_OUT_MAX_SIZE (64)

#define USBD_STR_0 (0x00)
#define USBD_STR_MANUF (0x01)
#define USBD_STR_PRODUCT (0x02)
#define USBD_STR_SERIAL (0x03)
#define USBD_STR_CDC_DEBUG (0x04)
#if NET_ENABLE_USB_NCM
    #define USBD_STR_CDC_NCM (0x05)
    #define USBD_STR_CDC_NCM_MAC (0x06)
    #define USBD_STR_RPI_RESET (0x07)
#else
    #define USBD_STR_CDC_PPP (0x05)
#define USBD_STR_RPI_RESET (0x06)
#endif

#define TUD_RPI_RESET_DESCRIPTOR(_itfnum, _stridx) \
    9, TUSB_DESC_INTERFACE, _itfnum, 0, 0, TUSB_CLASS_VENDOR_SPECIFIC, RESET_INTERFACE_SUBCLASS, RESET_INTERFACE_PROTOCOL, _stridx,

static const tusb_desc_device_t usbd_desc_device = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
#if PICO_STDIO_USB_ENABLE_RESET_VIA_VENDOR_INTERFACE && PICO_STDIO_USB_RESET_INTERFACE_SUPPORT_MS_OS_20_DESCRIPTOR
    .bcdUSB = 0x0210,
#else
    .bcdUSB = 0x0200,
#endif
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = USBD_VID,
    .idProduct = USBD_PID,
    .bcdDevice = 0x0100,
    .iManufacturer = USBD_STR_MANUF,
    .iProduct = USBD_STR_PRODUCT,
    .iSerialNumber = USBD_STR_SERIAL,
    .bNumConfigurations = 1,
};

static const uint8_t usbd_desc_cfg[USBD_DESC_LEN] = {
    TUD_CONFIG_DESCRIPTOR(
        1,
        USBD_ITF_MAX,
        USBD_STR_0,
        USBD_DESC_LEN,
        USBD_CONFIGURATION_DESCRIPTOR_ATTRIBUTE,
        USBD_MAX_POWER_MA
    ),

    TUD_CDC_DESCRIPTOR(
        USBD_ITF_CDC_DEBUG,
        USBD_STR_CDC_DEBUG,
        USBD_CDC_DEBUG_EP_CMD,
        USBD_CDC_CMD_MAX_SIZE,
        USBD_CDC_DEBUG_EP_OUT,
        USBD_CDC_DEBUG_EP_IN,
        USBD_CDC_IN_OUT_MAX_SIZE
    ),

#if NET_ENABLE_USB_NCM
    TUD_CDC_NCM_DESCRIPTOR(
        USBD_ITF_CDC_NCM,
        USBD_STR_CDC_NCM,
        USBD_STR_CDC_NCM_MAC,
        USBD_CDC_NCM_EP_NOTIF,
        USBD_CDC_CMD_MAX_SIZE,
        USBD_CDC_NCM_EP_OUT,
        USBD_CDC_NCM_EP_IN,
        CFG_TUD_NET_ENDPOINT_SIZE,
        CFG_TUD_NET_MTU
    ),
#else
    TUD_CDC_DESCRIPTOR(
        USBD_ITF_CDC_PPP,
        USBD_STR_CDC_PPP,
        USBD_CDC_PPP_EP_CMD,
        USBD_CDC_CMD_MAX_SIZE,
        USBD_CDC_PPP_EP_OUT,
        USBD_CDC_PPP_EP_IN,
        USBD_CDC_IN_OUT_MAX_SIZE
    ),
#endif

#if PICO_STDIO_USB_ENABLE_RESET_VIA_VENDOR_INTERFACE
    TUD_RPI_RESET_DESCRIPTOR(USBD_ITF_RPI_RESET, USBD_STR_RPI_RESET)
#endif
};

static char usbd_serial_str[PICO_UNIQUE_BOARD_ID_SIZE_BYTES * 2 + 1];

static const char* const usbd_desc_str[] = {
    [USBD_STR_MANUF] = USBD_MANUFACTURER,
    [USBD_STR_PRODUCT] = USBD_PRODUCT,
    [USBD_STR_SERIAL] = usbd_serial_str,
    [USBD_STR_CDC_DEBUG] = "Debug CDC",
#if NET_ENABLE_USB_NCM
    [USBD_STR_CDC_NCM] = "USB NCM",
#else
    [USBD_STR_CDC_PPP] = "PPP CDC",
#endif
#if PICO_STDIO_USB_ENABLE_RESET_VIA_VENDOR_INTERFACE
    [USBD_STR_RPI_RESET] = "Reset",
#endif
};

const uint8_t* tud_descriptor_device_cb(void) {
    return (const uint8_t*)&usbd_desc_device;
}

const uint8_t* tud_descriptor_configuration_cb(__unused uint8_t index) {
    return usbd_desc_cfg;
}

const uint16_t* tud_descriptor_string_cb(uint8_t index, __unused uint16_t langid) {
#ifndef USBD_DESC_STR_MAX
#define USBD_DESC_STR_MAX (20)
#elif USBD_DESC_STR_MAX > 127
#error USBD_DESC_STR_MAX too high (max is 127)
#elif USBD_DESC_STR_MAX < 17
#error USBD_DESC_STR_MAX too low (min is 17)
#endif
    static uint16_t desc_str[USBD_DESC_STR_MAX];

    if (!usbd_serial_str[0]) {
        pico_get_unique_board_id_string(usbd_serial_str, sizeof(usbd_serial_str));
    }

    uint8_t len;
    if (index == 0) {
        desc_str[1] = 0x0409;
        len = 1;
    } else {
#if NET_ENABLE_USB_NCM
        if (index == USBD_STR_CDC_NCM_MAC) {
            const char* str = packetrf_usb_ncm_mac_string();
            for (len = 0; len < USBD_DESC_STR_MAX - 1 && str[len]; ++len) {
                desc_str[1 + len] = (uint16_t)str[len];
            }
            desc_str[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2 * len + 2));
            return desc_str;
        }
#endif
        if (index >= sizeof(usbd_desc_str) / sizeof(usbd_desc_str[0])) {
            return NULL;
        }
        const char* str = usbd_desc_str[index];
        for (len = 0; len < USBD_DESC_STR_MAX - 1 && str[len]; ++len) {
            desc_str[1 + len] = (uint16_t)str[len];
        }
    }

    desc_str[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2 * len + 2));
    return desc_str;
}
