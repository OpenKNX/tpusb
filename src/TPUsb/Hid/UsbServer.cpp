#include "TPUsb/Hid/UsbServer.h"

#include <Arduino.h>
#include <string.h>

namespace TPUsb
{
namespace Hid
{

namespace
{

// Device feature services and features (09_03 §3.5.3.2, §3.5.3.3 p. 28-35).
constexpr uint8_t FEATURE_GET = 0x01;
constexpr uint8_t FEATURE_RESPONSE = 0x02;
constexpr uint8_t FEATURE_INFO = 0x04;

constexpr uint8_t FEATURE_SUPPORTED_EMI = 0x01;
constexpr uint8_t FEATURE_DEVICE_DESCRIPTOR = 0x02;
constexpr uint8_t FEATURE_BUS_STATUS = 0x03;
constexpr uint8_t FEATURE_MANUFACTURER = 0x04;
constexpr uint8_t FEATURE_ACTIVE_EMI = 0x05;

constexpr uint16_t SUPPORTED_CEMI = 0x0004;

} // namespace

UsbServer::UsbServer(TPUart::Interface::Abstract &interface, Device &device, Trace &trace, TpLink::Options options)
    : _trace(trace), _device(device), _link(interface, device, trace, options), _cemi(device, _link, trace, *this)
{
}

void UsbServer::begin()
{
    _link.begin(_cemi);
}

void UsbServer::loop()
{
    _link.loop();
    _cemi.loop();
    _device.store().loop(_link.quiet() && !_cemi.managementOpen());

    // Report a change of the bus status unsolicited (§3.5.3.3.4 p. 33).
    bool bus = busStatus();
    if (bus != _reportedBus)
    {
        _reportedBus = bus;
        _trace.event(bus ? "bus connected" : "bus disconnected");
        const uint8_t value = bus ? 1 : 0;
        sendFeature(FEATURE_INFO, FEATURE_BUS_STATUS, &value, 1);
    }

    // From the command on nothing new enters the output, so it runs empty or becomes stale (below).
    if ((_cemi.bootloaderRequested() || _cemi.modeSwitchRequested()) && (_count > 0 || !_leaving))
    {
        _leaving = true;
        _leavingAt = millis();
    }

    // If the computer collects nothing, no program is there. What is still waiting would be stale at the next opening.
    if (_count > 0 && millis() - _headSince >= READ_TIMEOUT_MS)
    {
        _trace.event("host not reading, %u reports discarded", (unsigned)_count);
        clearOutput();
    }
}

bool UsbServer::bootloaderDue() const
{
    return _leaving && _cemi.bootloaderRequested() && millis() - _leavingAt >= BOOTLOADER_DELAY_MS;
}

bool UsbServer::modeSwitchDue() const
{
    return _leaving && _cemi.modeSwitchRequested() && !_cemi.bootloaderRequested() && millis() - _leavingAt >= BOOTLOADER_DELAY_MS;
}

// The operating mode FFh ("no layer") also counts as disconnected (test case 3.6.4.4 p. 53, steps 20 to 25).
bool UsbServer::busStatus() const
{
    return _link.connected() && _device.commMode() != COMM_MODE_NONE;
}

// ---- Computer there or not ----

void UsbServer::hostPresent(bool present)
{
    if (present == _present) return;
    _present = present;
    _trace.event(present ? "USB configured" : "USB disconnected");

    _assembler.clear();
    clearOutput();
    _cemi.resetSession();
}

// The operating mode stays: after waking up the computer knows nothing of a change.
void UsbServer::hostSuspended()
{
    _trace.event("USB suspended");
    _assembler.clear();
    clearOutput();
    _link.drop();
}

// ---- From the computer ----

void UsbServer::receiveReport(const uint8_t *report, uint32_t us)
{
    _trace.report(true, us, report);

    switch (_assembler.push(report))
    {
        case HidAssembler::Result::Pending:
            return;
        case HidAssembler::Result::Dropped:
            _trace.event("report discarded");
            return;
        case HidAssembler::Result::Complete:
            break;
    }

    if (_assembler.manufacturer() != 0) return; // manufacturer-specific extension, none here
    if (_assembler.protocol() == PROTOCOL_FEATURE)
        feature(_assembler.service(), _assembler.body(), _assembler.bodyLength());
    else if (_assembler.protocol() == PROTOCOL_KNX && _assembler.service() == EMI_CEMI)
        _cemi.receive(_assembler.body(), _assembler.bodyLength());
    else
        _trace.event("protocol %02X/%02X ignored", _assembler.protocol(), _assembler.service()); // §3.4.2.2 p. 25
}

// Only device feature get is answered; set, response and info have no effect (test cases p. 50-54, and a
// set to an unsupported EMI type remains without reaction, p. 34).
// ASSUMPTION: the device does not answer an unknown feature, the spec names no error reply.
void UsbServer::feature(uint8_t service, const uint8_t *body, size_t length)
{
    if (service != FEATURE_GET || length == 0) return;

    uint16_t value = 0;
    size_t size = 2;
    switch (body[0])
    {
        case FEATURE_SUPPORTED_EMI:
            value = SUPPORTED_CEMI;
            break;
        case FEATURE_DEVICE_DESCRIPTOR:
            value = TPUSB_MASK;
            break;
        case FEATURE_BUS_STATUS:
            value = busStatus() ? 1 : 0;
            size = 1;
            break;
        case FEATURE_MANUFACTURER:
            value = _device.manufacturer();
            break;
        case FEATURE_ACTIVE_EMI:
            value = EMI_CEMI;
            size = 1;
            break;
        default:
            _trace.event("feature %02X unknown", body[0]);
            return;
    }
    const uint8_t data[2] = {(uint8_t)(value >> 8), (uint8_t)value};
    sendFeature(FEATURE_RESPONSE, body[0], data + 2 - size, size);
}

// ---- To the computer ----

void UsbServer::sendFeature(uint8_t service, uint8_t id, const uint8_t *data, size_t length)
{
    uint8_t body[3] = {id};
    memcpy(body + 1, data, length);
    send(PROTOCOL_FEATURE, service, body, 1 + length, true);
}

bool UsbServer::sendCemi(const uint8_t *cemi, size_t length, bool important)
{
    return send(PROTOCOL_KNX, EMI_CEMI, cemi, length, important);
}

bool UsbServer::send(uint8_t protocol, uint8_t service, const uint8_t *body, size_t length, bool important)
{
    if (!_present || _leaving) return false;

    size_t needed = reportCount(length);
    if (needed == 0 || _count + needed > REPORTS - (important ? 0 : RESERVE))
    {
        countDropped();
        return false;
    }

    _dropping = false;
    if (_count == 0) _headSince = millis();
    for (size_t i = 0; i < needed; i++)
        buildReport(_reports[(_head + _count++) % REPORTS], i, protocol, service, body, length);
    return true;
}

void UsbServer::countDropped()
{
    _dropped++;
    if (!_dropping) _trace.event("output full, messages discarded (total %lu)", (unsigned long)_dropped);
    _dropping = true;
}

void UsbServer::reportSent()
{
    if (_count == 0) return;
    _trace.report(false, micros(), _reports[_head]);
    _head = (_head + 1) % REPORTS;
    _count--;
    _headSince = millis();
}

void UsbServer::clearOutput()
{
    if (_count > 0) _cemi.outputLost();
    _count = 0;
    _dropping = false;
}

} // namespace Hid
} // namespace TPUsb
