#include "TPUsb/Network/IpServer.h"

#include <Arduino.h>

namespace TPUsb
{
namespace Network
{

void IpServer::loop(bool idle)
{
    _link.loop();
    _cemi.loop();
    _device.store().loop(_link.quiet() && !_cemi.managementOpen());
    _knx.loop();

    // The bus status is in the trace; it is not actively reported to the computer (tunnelling v1 has no feature info).
    bool bus = _link.connected();
    if (bus != _reportedBus)
    {
        _reportedBus = bus;
        _trace.event(bus ? "bus connected" : "bus disconnected");
    }

    // From the command on nothing new enters the output (sendCemi), so it runs empty. If the computer does not collect the reply,
    // the command applies anyway (as with UsbServer).
    uint32_t now = millis();
    if ((_cemi.bootloaderRequested() || _cemi.modeSwitchRequested()) && !_leaving)
    {
        if (!_asked)
        {
            _asked = true;
            _askedAt = now;
        }
        _outputIdle = idle && _knx.managementIdle();
        if (_outputIdle || now - _askedAt >= LEAVE_PATIENCE_MS)
        {
            _leaving = true;
            _leavingAt = now;
        }
    }
}

void IpServer::hostPresent(bool present)
{
    if (present == _present) return;
    _present = present;
    _trace.event(present ? "USB configured" : "USB disconnected");
    _knx.reset();
    _cemi.resetSession();
}

void IpServer::setAddress(uint32_t address)
{
    _knx.reset();
    _cemi.resetSession(true);
    _knx.setAddress(address);
}

bool IpServer::bootloaderDue() const
{
    return _leaving && _cemi.bootloaderRequested() && millis() - _leavingAt >= LEAVE_DELAY_MS;
}

bool IpServer::modeSwitchDue() const
{
    return _leaving && _cemi.modeSwitchRequested() && !_cemi.bootloaderRequested() && millis() - _leavingAt >= LEAVE_DELAY_MS;
}

} // namespace Network
} // namespace TPUsb
