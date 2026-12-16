#pragma once
#include <stddef.h>
#include <stdint.h>

#include "TPUsb/Cemi.h"
#include "TPUsb/Device.h"
#include "TPUsb/Management.h"
#include "TPUsb/TpLink.h"
#include "TPUsb/Trace.h"

namespace TPUsb
{

// Way to the computer.
class CemiOutput
{
  public:
    virtual ~CemiOutput() = default;

    // important: replies and confirmations; they find room even when bus traffic fills the queue.
    // false: discarded.
    virtual bool sendCemi(const uint8_t *cemi, size_t length, bool important) = 0;
    virtual void discardOutput() = 0;
};

// Manufacturer-specific property in the device object through which the computer starts the bootloader. PID from the free range
// (03_07_01 v02.01.01 §2.1.7.2.6 p. 18: 155-255, 06_02_01 v01.01.01 p. 7: 201-255). Reading returns BOOTLOADER_MARKER, by which
// tpusb can be recognised; only writing exactly this key takes effect.
constexpr uint8_t PID_TPUSB_BOOTLOADER = 250;
constexpr size_t BOOTLOADER_SIZE = 8;
constexpr uint8_t BOOTLOADER_MARKER[BOOTLOADER_SIZE] = {'t', 'p', 'u', 's', 'b', 0, 0, 0};
constexpr uint8_t BOOTLOADER_KEY[BOOTLOADER_SIZE] = {'t', 'p', 'u', 's', 'b', 'B', 'T', 'L'};

// Manufacturer-specific property in the device object through which the computer switches the USB mode (HID or network). Like the
// bootloader property from the free range (PID 251, next to 250), reachable only over USB or KNXnet/IP device management,
// never over the bus. Reading returns MODE_MARKER with the current mode in the last octet; writing takes effect only
// with MODE_KEY and the mode (0 = HID, 1 = network) in the last octet. Applies from the restart that the owner performs
// after the reply has been collected.
constexpr uint8_t PID_TPUSB_MODE = 251;
constexpr size_t MODE_SIZE = 8;
constexpr uint8_t MODE_KEY[MODE_SIZE - 1] = {'t', 'p', 'u', 's', 'b', 'M', 'D'};

// cEMI server (03_06_03 v01.04.02 §4): data link layer, bus monitor and local management.
class CemiServer : public TpListener, public ManagementOutput
{
  private:
    Device &_device;
    TpLink &_link;
    Trace &_trace;
    CemiOutput &_output;
    Management _management;

    uint8_t _monitorSequence = 0;
    bool _monitorLost = false;

    bool _bootloader = false;
    bool _modeSwitch = false;
    UsbMode _requestedMode = UsbMode::Hid;

    void dataRequest(const uint8_t *cemi, size_t length);
    void rejectTooLong(const uint8_t *cemi, size_t length);
    void propertyRequest(const uint8_t *cemi, size_t length);
    PropertyError bootloaderProperty(bool writing, uint8_t count, uint16_t start, const uint8_t *data, size_t length, uint8_t *out, size_t &size);
    PropertyError modeProperty(bool writing, uint8_t count, uint16_t start, const uint8_t *data, size_t length, uint8_t *out, size_t &size);
    void resetRequest();
    void applyCommMode();
    void confirm(const uint8_t *tp, bool positive);
    void indicate(const uint8_t *tp);

  public:
    CemiServer(Device &device, TpLink &link, Trace &trace, CemiOutput &output)
        : _device(device), _link(link), _trace(trace), _output(output), _management(device, trace, *this)
    {
    }

    void receive(const uint8_t *cemi, size_t length);
    void loop();

    // What was already accepted did not reach the computer: the next bus monitor message shows the gap.
    void outputLost() { _monitorLost = true; }

    // Session of the computer ended (USB disconnected): initial state. Programming mode stays on request (tunnel closed, the
    // device itself is still there).
    void resetSession(bool keepProgrammingMode = false);

    // Set the operating mode (PID_COMM_MODE) as if the computer had written it: counter and bus monitor of the TpLink follow.
    void setCommMode(uint8_t mode);

    bool managementOpen() const { return _management.open(); }

    // The computer has requested the bootloader.
    bool bootloaderRequested() const { return _bootloader; }

    // The computer has requested the other USB mode (with PID_TPUSB_MODE); requestedMode() names it. The restart is done by the
    // owner.
    bool modeSwitchRequested() const { return _modeSwitch; }
    UsbMode requestedMode() const { return _requestedMode; }

    // TpListener
    void telegramReceived(const uint8_t *tp, size_t length) override;
    void telegramConfirmed(const uint8_t *tp, size_t length, bool fromHost, bool positive) override;
    void monitorReceived(const uint8_t *data, size_t length, uint32_t at, bool error, bool lost) override;

    // ManagementOutput
    void respond(const uint8_t *tp, size_t length, bool toHost) override;
};

} // namespace TPUsb
