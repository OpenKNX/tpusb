#pragma once
#include <stdint.h>

namespace TPUsb
{

// Physical address of a device to which none has been assigned yet: 15.15.255 (03_05_01 v01.10.01 §3.3 Table 3 p. 20).
constexpr uint16_t UNASSIGNED_ADDRESS = 0xFFFF;

// How the device reports itself in network mode (USB network card with KNXnet/IP server).
struct NetworkIdentity
{
    uint16_t _usbProduct;           // own USB PID so that the computer does not pick the remembered driver of the HID mode
    const char *_usbProductText;
    const char *_adapterText;       // interface text of the card; Windows calls it "<USB manufacturer> <text>"
    const char *_name;              // display name in KNXnet/IP (DIB Device Info), at most 30 characters
};

// Under which identifier and name the device reports itself. Set only at the top of main.cpp.
struct DeviceIdentity
{
    uint16_t _usbVendor;
    uint16_t _usbProduct;
    const char *_usbManufacturerText;
    const char *_usbProductText;
    uint16_t _knxManufacturer; // Device Feature 04, PID_MANUFACTURER_ID, upper half of the serial number
    uint16_t _defaultAddress;  // physical address as long as none is stored
    NetworkIdentity _network = {};
};

} // namespace TPUsb
