#pragma once
#include <stddef.h>
#include <stdint.h>

// The switches of the project. Each can be given as build flag (-D TPUSB_...). Name, identifiers and address of the
// device are not here but at the top of main.cpp.

// Trace of all HID reports (Trace.h). With 0 it costs neither memory nor time.
#ifndef TPUSB_TRACE
    #define TPUSB_TRACE 0
#endif

// Acknowledge all group telegrams ("non-selective L2-acknowledge for multicast", optional for an interface:
// 06 Profiles v02.02.01 p. 105, row 3.1.2). Default off: a test interface should not hide missing
// receivers.
#ifndef TPUSB_ACK_GROUPS
    #define TPUSB_ACK_GROUPS 0
#endif

// Mask (Device Feature 02, PID_DEVICE_DESCRIPTOR, A_DeviceDescriptor_Read): 0310h = "TP1 USB interface v1"
// (03_05_01 v01.10.01 Table 7 p. 25), the only TP interface profile with requirements in 06 Profiles §8.2.
#ifndef TPUSB_MASK
    #define TPUSB_MASK 0x0310
#endif

namespace TPUsb
{

constexpr uint16_t MAX_APDU = 254; // highest value of PID_MAX_APDU_LENGTH, 255 is the escape code (03_05_01 p. 46)
constexpr size_t TP_FRAME_MAX = 263;

} // namespace TPUsb
