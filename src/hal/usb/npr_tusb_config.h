#pragma once

#include "pico/stdio_usb.h"

#if !defined(LIB_TINYUSB_HOST)
#define CFG_TUSB_RHPORT0_MODE (OPT_MODE_DEVICE)

#ifndef CFG_TUD_CDC
#if NET_ENABLE_USB_NCM
#define CFG_TUD_CDC (1)
#else
#define CFG_TUD_CDC (2)
#endif
#endif

#ifndef CFG_TUD_CDC_RX_BUFSIZE
#define CFG_TUD_CDC_RX_BUFSIZE (TUD_OPT_HIGH_SPEED ? 512 : 64)
#endif
#ifndef CFG_TUD_CDC_TX_BUFSIZE
#define CFG_TUD_CDC_TX_BUFSIZE (TUD_OPT_HIGH_SPEED ? 512 : 64)
#endif
#ifndef CFG_TUD_CDC_EP_BUFSIZE
#define CFG_TUD_CDC_EP_BUFSIZE (TUD_OPT_HIGH_SPEED ? 512 : 64)
#endif

#if !PICO_STDIO_USB_ENABLE_RESET_VIA_VENDOR_INTERFACE
#define CFG_TUD_VENDOR (0)
#else
#define CFG_TUD_VENDOR (1)
#define CFG_TUD_VENDOR_RX_BUFSIZE (256)
#define CFG_TUD_VENDOR_TX_BUFSIZE (256)
#endif

#ifndef CFG_TUD_NCM
#if NET_ENABLE_USB_NCM
#define CFG_TUD_NCM (1)
#else
#define CFG_TUD_NCM (0)
#endif
#endif

#ifndef CFG_TUD_NET_MTU
#define CFG_TUD_NET_MTU (1514)
#endif

#ifndef CFG_TUD_NCM_OUT_NTB_MAX_SIZE
#define CFG_TUD_NCM_OUT_NTB_MAX_SIZE (3200)
#endif

#ifndef CFG_TUD_NCM_IN_NTB_MAX_SIZE
#define CFG_TUD_NCM_IN_NTB_MAX_SIZE (3200)
#endif

#endif
