// Settings for the NCM class of TinyUSB on the PC (test/test_tpusb/ncm_host.c): only what ncm_device.c needs.
#pragma once
#define CFG_TUSB_MCU OPT_MCU_RP2040
#define CFG_TUSB_OS OPT_OS_NONE
#define CFG_TUSB_DEBUG 0
#define CFG_TUD_ENABLED 1
#define CFG_TUD_ENDPOINT0_SIZE 64
#define CFG_TUD_CDC 0
#define CFG_TUD_MSC 0
#define CFG_TUD_HID 0
#define CFG_TUD_MIDI 0
#define CFG_TUD_VENDOR 0
#define CFG_TUD_NCM 1
#define CFG_TUD_ECM_RNDIS 0
#define CFG_TUD_NCM_IN_NTB_MAX_SIZE 1700
#define CFG_TUD_NCM_OUT_NTB_MAX_SIZE 1700
#define CFG_TUD_NCM_OUT_NTB_N 1 // as in the firmware: one receive buffer
#define CFG_TUD_NCM_IN_NTB_N 1
