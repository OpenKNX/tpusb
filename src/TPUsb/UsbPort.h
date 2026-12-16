#pragma once
#include <stddef.h>
#include <stdint.h>

#include "TPUsb/AddressStore.h"
#include "TPUsb/DeviceIdentity.h"

namespace TPUsb
{

// The only access to TinyUSB (device only). RULE: outside UsbPort.cpp nothing calls TinyUSB, not even through
// Serial - checked by scripts/check_usb_lock.py, reasoning in docs/agents/Architecture.md.
//
// Everything here belongs in the main context and never waits.
namespace UsbPort
{

// Attach as HID device (Hid) or as USB network card (Network, CDC-NCM), with trace additionally as serial
// interface. The strings must remain valid. mac: the Ethernet address that the computer gets for its side of the card
// (6 octets, network mode only).
void begin(const DeviceIdentity &identity, UsbMode mode, const uint8_t *mac);

// The computer has opened and closed the console at 1200 baud: bootloader requested (main.cpp starts it).
bool bootloaderRequested();

// Detach USB (before the bootloader).
void detach();

bool mounted();
bool suspended();

// The next report from the computer including time of reception, nullptr if none is waiting. pop() takes it out.
const uint8_t *front(uint32_t &us);
void pop();
uint32_t lostReports(); // lost because the input was full

// Give a report to the computer, including report ID. false: the previous one has not been collected yet or the computer is missing.
bool send(const uint8_t *report);

// ---- network mode only ----

// The next Ethernet frame from the computer, nullptr if none is waiting; netPop() takes it out. Also a swallowed
// (too large) frame is counted.
const uint8_t *netFront(size_t &length);
void netPop();
uint32_t netStalls(); // callbacks that were rejected because of the full ring
uint32_t netLost(); // frames that were not accepted (too large)

// Give a frame to the computer (it is copied). false: no room in the send buffer of the USB driver or the computer has not yet
// activated the card; try again later.
bool netSend(const uint8_t *frame, size_t length);

bool consoleOpen();

// All or nothing. false: no room or nobody is listening.
bool print(const char *text, size_t length);

} // namespace UsbPort
} // namespace TPUsb
