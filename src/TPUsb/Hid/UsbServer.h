#pragma once
#include <stddef.h>
#include <stdint.h>

#include "TPUsb/CemiServer.h"
#include "TPUsb/Device.h"
#include "TPUsb/Hid/HidFrame.h"
#include "TPUsb/TpLink.h"
#include "TPUsb/Trace.h"

namespace TPUsb
{
namespace Hid
{

// Bus access server over HID (09_03 v01.04.04 §3.5) and at the same time the whole device without hardware: main.cpp, the tests
// and the host program only pass reports in and out.
class UsbServer : public CemiOutput
{
  public:
    static constexpr size_t REPORTS = 96;
    static constexpr size_t RESERVE = 16; // only for replies and confirmations
    static constexpr uint32_t READ_TIMEOUT_MS = 1000;
    static constexpr uint32_t BOOTLOADER_DELAY_MS = 100; // time for the last report on the cable

  private:
    Trace &_trace;
    Device &_device;
    TpLink _link;
    CemiServer _cemi;
    HidAssembler _assembler;

    bool _present = false; // USB set up
    bool _reportedBus = false;

    // Output. A message fits in completely or not at all.
    uint8_t _reports[REPORTS][REPORT_SIZE];
    size_t _head = 0;
    size_t _count = 0;
    uint32_t _headSince = 0;
    bool _dropping = false;
    uint32_t _leavingAt = 0; // last time something was still in the output
    bool _leaving = false;   // bootloader or USB mode: restart after the reply
    uint32_t _dropped = 0; // messages

    bool send(uint8_t protocol, uint8_t service, const uint8_t *body, size_t length, bool important);
    void feature(uint8_t service, const uint8_t *body, size_t length);
    void sendFeature(uint8_t service, uint8_t id, const uint8_t *data, size_t length);
    void clearOutput();
    void countDropped();

  public:
    UsbServer(TPUart::Interface::Abstract &interface, Device &device, Trace &trace, TpLink::Options options);

    void begin();
    void loop();

    // USB set up or disconnected; in suspend the computer takes nothing.
    void hostPresent(bool present);
    void hostSuspended();
    bool present() const { return _present; }

    // A report from the computer, REPORT_SIZE octets; us: time of reception.
    void receiveReport(const uint8_t *report, uint32_t us);

    // The next report to the computer, nullptr if none is waiting. reportSent() takes it out.
    const uint8_t *nextReport() const { return _count > 0 ? _reports[_head] : nullptr; }
    void reportSent();

    // Now into the bootloader: the computer requested it and collected the reply (or no longer reads).
    bool bootloaderDue() const;

    // Now restart with the other USB mode (requestedMode()): likewise.
    bool modeSwitchDue() const;
    UsbMode requestedMode() const { return _cemi.requestedMode(); }

    // What the computer sees as bus connection status.
    bool busStatus() const;
    uint32_t dropped() const { return _dropped; }
    TpLink &link() { return _link; }

    // CemiOutput
    bool sendCemi(const uint8_t *cemi, size_t length, bool important) override;
    void discardOutput() override { clearOutput(); }
};

} // namespace Hid
} // namespace TPUsb
