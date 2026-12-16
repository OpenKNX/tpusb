#include "TPUsb/CemiServer.h"

#include <Arduino.h>
#include <string.h>

namespace TPUsb
{

void CemiServer::receive(const uint8_t *cemi, size_t length)
{
    if (length == 0) return;
    switch (cemi[0])
    {
        case L_DATA_REQ:
            dataRequest(cemi, length);
            break;
        case M_PROP_READ_REQ:
        case M_PROP_WRITE_REQ:
            propertyRequest(cemi, length);
            break;
        case M_FUNC_PROP_COMMAND_REQ:
        case M_FUNC_PROP_STATE_READ_REQ:
            // No function property present: reply without return code and data (§4.1.7.4 p. 111).
            if (length >= 5)
            {
                uint8_t answer[5];
                memcpy(answer, cemi, sizeof(answer));
                answer[0] = M_FUNC_PROP_CON;
                _output.sendCemi(answer, sizeof(answer), true);
            }
            break;
        case M_RESET_REQ:
            resetRequest();
            break;
        default:
            break; // unknown codes are skipped (§4.1.3.3 p. 60)
    }
}

// ---- Data Link Layer ----

void CemiServer::dataRequest(const uint8_t *cemi, size_t length)
{
    // In bus monitor mode there is neither L_Data.req nor L_Data.con (Table 13 p. 98).
    if (_device.commMode() == COMM_MODE_BUSMONITOR)
    {
        _trace.event("L_Data.req ignored in busmonitor mode");
        return;
    }

    uint8_t tp[TP_FRAME_MAX];
    size_t size = cemiToTp(cemi, length, _device.address(), tp);
    if (size == 0)
    {
        rejectTooLong(cemi, length);
        return;
    }

    // Without an own address there is no source address (§4.1.5.3.3 p. 78).
    if (_device.address() == 0)
    {
        confirm(tp, false);
        return;
    }

    // To the own address: the telegram stays in the house, on the bus there would be no receiver. It is confirmed
    // positively, replies arrive as L_Data.ind with the own source address.
    // ASSUMPTION: the spec says nothing about local delivery.
    TpFields fields = tpFields(tp);
    if (!fields._group && fields._destination == _device.address())
    {
        confirm(tp, true);
        _management.receive(tp, true);
        return;
    }

    if (_link.send(tp, size, true)) return;
    _trace.event("transmit queue full");
    confirm(tp, false);
}

// Length field 255 (escape code): not onto the bus, negative confirmation (03_02_02 v01.03.03 §2.4.2 p. 38).
// Everything else unusable is skipped.
void CemiServer::rejectTooLong(const uint8_t *cemi, size_t length)
{
    size_t at = length >= 2 ? 2 + (size_t)cemi[1] : length;
    if (length != at + 8 + 255 || cemi[at + 6] != 255)
    {
        _trace.event("L_Data.req malformed");
        return;
    }

    uint8_t answer[2 + 8 + 255];
    answer[0] = L_DATA_CON;
    answer[1] = 0;
    memcpy(answer + 2, cemi + at, sizeof(answer) - 2);
    answer[2] = (uint8_t)((answer[2] & 0x7F) | 0x01);
    answer[4] = (uint8_t)(_device.address() >> 8);
    answer[5] = (uint8_t)_device.address();
    _output.sendCemi(answer, sizeof(answer), true);
}

void CemiServer::confirm(const uint8_t *tp, bool positive)
{
    uint8_t cemi[CEMI_L_DATA_MAX];
    size_t length = tpToCemi(L_DATA_CON, tp, !positive, cemi);
    _output.sendCemi(cemi, length, true);
}

void CemiServer::indicate(const uint8_t *tp)
{
    if (_device.commMode() != COMM_MODE_LINK) return;
    uint8_t cemi[CEMI_L_DATA_MAX];
    size_t length = tpToCemi(L_DATA_IND, tp, false, cemi);
    _output.sendCemi(cemi, length, false);
}

void CemiServer::telegramReceived(const uint8_t *tp, size_t length)
{
    (void)length;
    TpFields fields = tpFields(tp);

    bool handled = _management.receive(tp, false);

    // Individually addressed only to the own address (03_05_01 §4.7.6.3.1 p. 114), groups and broadcast all: there is no
    // group address table. What the management answers, the computer does not get as well - it would have to reject a foreign
    // T_Connect itself according to §4.7.6.3.2 and would thereby tear down the connection.
    if (fields._group || (fields._destination == _device.address() && !handled)) indicate(tp);
}

void CemiServer::telegramConfirmed(const uint8_t *tp, size_t length, bool fromHost, bool positive)
{
    (void)length;
    if (!fromHost) return;

    // If this device accepts the broadcast itself, it has a receiver - even if nobody acknowledges it on the bus.
    // ASSUMPTION as with the own address.
    bool own = _management.accepts(tpFields(tp));
    confirm(tp, positive || own);
    if (own) _management.receive(tp, true);
}

void CemiServer::respond(const uint8_t *tp, size_t length, bool toHost)
{
    if (toHost)
        indicate(tp);
    else if (!_link.send(tp, length, false))
        _trace.event("transmit queue full");
}

// ---- Bus monitor ----

// Additional info status (03h) and timestamp (04h), then the raw frame (§4.1.5.8.1 p. 96-98). Clock: 1 µs.
void CemiServer::monitorReceived(const uint8_t *data, size_t length, uint32_t at, bool error, bool lost)
{
    uint8_t sequence = _monitorSequence++ & 0x07;
    _monitorLost |= lost;
    if (_device.commMode() != COMM_MODE_BUSMONITOR) return;

    uint8_t status = (uint8_t)((error ? 0x80 : 0x00) | (_monitorLost ? 0x08 : 0x00) | sequence);
    uint8_t cemi[9 + TP_FRAME_MAX] = {L_BUSMON_IND, 7, 0x03, 1, status, 0x04, 2, (uint8_t)(at >> 8), (uint8_t)at};
    memcpy(cemi + 9, data, length);
    _monitorLost = !_output.sendCemi(cemi, 9 + length, false);
}

// ---- Management ----

// MC | object type (2) | instance | PID | count (4 bits), start index (12 bits) | data (§4.1.7.3 p. 105-109)
void CemiServer::propertyRequest(const uint8_t *cemi, size_t length)
{
    if (length < 7)
    {
        _trace.event("M_Prop request malformed");
        return;
    }

    bool writing = cemi[0] == M_PROP_WRITE_REQ;
    uint16_t objectType = (uint16_t)((cemi[1] << 8) | cemi[2]);
    uint8_t count = cemi[5] >> 4;
    uint16_t start = (uint16_t)(((cemi[5] & 0x0F) << 8) | cemi[6]);

    uint8_t answer[7 + Device::VALUE_MAX];
    memcpy(answer, cemi, 7);
    answer[0] = writing ? M_PROP_WRITE_CON : M_PROP_READ_CON;

    size_t size = 0;
    PropertyError error = PropertyError::Void;
    uint8_t mode = _device.commMode();
    uint16_t address = _device.address();
    if (cemi[3] == 1 && objectType == OBJECT_DEVICE && cemi[4] == PID_TPUSB_BOOTLOADER)
        error = bootloaderProperty(writing, count, start, cemi + 7, length - 7, answer + 7, size);
    else if (cemi[3] == 1 && objectType == OBJECT_DEVICE && cemi[4] == PID_TPUSB_MODE)
        error = modeProperty(writing, count, start, cemi + 7, length - 7, answer + 7, size);
    else if (cemi[3] == 1) // every object exists once
        error = writing ? _device.write(objectType, cemi[4], count, start, cemi + 7, length - 7)
                        : _device.read(objectType, cemi[4], count, start, answer + 7, size);

    if (error != PropertyError::None)
    {
        answer[5] &= 0x0F; // count 0, start index stays
        answer[7] = (uint8_t)error;
        size = 1;
    }
    _output.sendCemi(answer, 7 + size, true);

    if (_device.address() != address) _trace.event("address %04X (USB)", _device.address());
    if (_device.commMode() == mode) return;
    applyCommMode();
}

// The operating mode has changed: the bus monitor counter starts anew, the TpLink follows.
void CemiServer::applyCommMode()
{
    _monitorSequence = 0;
    _monitorLost = false;
    _link.setMonitor(_device.commMode() == COMM_MODE_BUSMONITOR);
    _trace.event("comm mode %02X", _device.commMode());
}

void CemiServer::setCommMode(uint8_t mode)
{
    if (_device.commMode() == mode) return;
    _device.setCommMode(mode);
    applyCommMode();
}

// Only here, not in Device: its properties are also reachable over the bus, this one must not be.
PropertyError CemiServer::bootloaderProperty(bool writing, uint8_t count, uint16_t start, const uint8_t *data, size_t length, uint8_t *out, size_t &size)
{
    if (count != 1 || start > 1) return PropertyError::IndexRange;
    if (!writing)
    {
        const uint8_t elements[2] = {0, 1};
        size = start == 0 ? sizeof(elements) : BOOTLOADER_SIZE;
        memcpy(out, start == 0 ? elements : BOOTLOADER_MARKER, size);
        return PropertyError::None;
    }
    if (start == 0) return PropertyError::ReadOnly;
    if (length != BOOTLOADER_SIZE) return PropertyError::TypeConflict;
    if (memcmp(data, BOOTLOADER_KEY, BOOTLOADER_SIZE) != 0) return PropertyError::OutOfRange;

    _trace.event("bootloader requested (USB)");
    _bootloader = true;
    return PropertyError::None;
}

// Only here, not in Device, for the same reason as with the bootloader. Writing records the mode in flash only at the
// restart (owner), here only the request.
PropertyError CemiServer::modeProperty(bool writing, uint8_t count, uint16_t start, const uint8_t *data, size_t length, uint8_t *out, size_t &size)
{
    if (count != 1 || start > 1) return PropertyError::IndexRange;
    if (!writing)
    {
        const uint8_t elements[2] = {0, 1};
        if (start == 0)
        {
            size = sizeof(elements);
            memcpy(out, elements, size);
            return PropertyError::None;
        }
        size = MODE_SIZE;
        memcpy(out, MODE_KEY, MODE_SIZE - 1);
        out[MODE_SIZE - 1] = (uint8_t)_device.mode();
        return PropertyError::None;
    }
    if (start == 0) return PropertyError::ReadOnly;
    if (length != MODE_SIZE) return PropertyError::TypeConflict;
    if (memcmp(data, MODE_KEY, MODE_SIZE - 1) != 0 || data[MODE_SIZE - 1] > (uint8_t)UsbMode::Network) return PropertyError::OutOfRange;

    UsbMode wanted = (UsbMode)data[MODE_SIZE - 1];
    if (wanted == _device.mode()) return PropertyError::None; // already so: nothing to do, no restart either
    _trace.event("mode switch requested: %s", wanted == UsbMode::Network ? "network" : "HID");
    _requestedMode = wanted;
    _modeSwitch = true;
    return PropertyError::None;
}

// Abort everything, start over, then M_Reset.ind (§4.1.7.5 p. 111-112).
void CemiServer::resetRequest()
{
    _trace.event("M_Reset.req");
    _output.discardOutput();
    resetSession();
    _link.restart();

    const uint8_t answer[1] = {M_RESET_IND};
    _output.sendCemi(answer, sizeof(answer), true);
}

void CemiServer::resetSession(bool keepProgrammingMode)
{
    _management.close();
    if (!keepProgrammingMode) _device.setProgrammingMode(false);
    _device.setCommMode(COMM_MODE_LINK);
    _monitorSequence = 0;
    _monitorLost = false;
    _link.setMonitor(false);
    _link.drop();
}

void CemiServer::loop()
{
    _device.setMediumAvailable(_link.connected());
    _management.loop();
}

} // namespace TPUsb
