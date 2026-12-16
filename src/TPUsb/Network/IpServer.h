#pragma once
#include <stddef.h>
#include <stdint.h>

#include "TPUsb/CemiServer.h"
#include "TPUsb/Device.h"
#include "TPUsb/Network/KnxIpServer.h"
#include "TPUsb/TpLink.h"
#include "TPUsb/Trace.h"

namespace TPUsb
{
namespace Network
{

// The whole device in network mode, without hardware, counterpart to UsbServer: the same TpLink, the same CemiServer, the same
// Device - only the path to the computer is a KNXnet/IP server instead of HID. The datagrams come in through udpReceived() and
// leave through the UdpOutput that the owner specifies (NetStack in the firmware, a socket in the PC program).
class IpServer : public CemiOutput
{
  public:
    static constexpr uint32_t LEAVE_DELAY_MS = 300;   // time for the reply on its way to the computer
    static constexpr uint32_t LEAVE_PATIENCE_MS = 3000; // this long the owner waits for a computer that does not collect the reply

  private:
    Trace &_trace;
    Device &_device;
    TpLink _link;
    CemiServer _cemi;
    KnxIpServer _knx;

    bool _present = false;
    bool _reportedBus = false;
    bool _leaving = false;
    bool _asked = false;
    uint32_t _askedAt = 0;
    uint32_t _leavingAt = 0;
    bool _outputIdle = true;

  public:
    IpServer(TPUart::Interface::Abstract &interface, Device &device, Trace &trace, TpLink::Options options, UdpOutput &udp, const KnxIpConfig &config)
        : _trace(trace), _device(device), _link(interface, device, trace, options), _cemi(device, _link, trace, *this), _knx(device, udp, trace, config)
    {
        _knx.attach(_cemi);
    }

    void begin() { _link.begin(_cemi); }

    // idle: nothing left on its way to the computer (the owner knows this from the NetStack); only then does the restart start counting.
    void loop(bool idle);

    // USB set up or disconnected: with the computer every connection is gone as well.
    void hostPresent(bool present);
    bool present() const { return _present; }

    // The own IP address has been found or lost (0). Connections to the old one are gone.
    void setAddress(uint32_t address);

    UdpReceiver &receiver() { return _knx; }
    TpLink &link() { return _link; }
    KnxIpServer &knx() { return _knx; }

    // Now into the bootloader or restart with the other USB mode: the computer requested it and got the reply.
    bool bootloaderDue() const;
    bool modeSwitchDue() const;
    UsbMode requestedMode() const { return _cemi.requestedMode(); }

    // CemiOutput: everything goes to the KNXnet/IP server.
    bool sendCemi(const uint8_t *cemi, size_t length, bool important) override { return _leaving ? false : _knx.sendCemi(cemi, length, important); }
    void discardOutput() override { _knx.discardOutput(); }
};

} // namespace Network
} // namespace TPUsb
