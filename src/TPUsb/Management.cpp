#include "TPUsb/Management.h"

#include <Arduino.h>
#include <string.h>

namespace TPUsb
{

namespace
{

// TPCI (03_03_04 v01.02.03 §2).
constexpr uint8_t T_CONNECT = 0x80;
constexpr uint8_t T_DISCONNECT = 0x81;
constexpr uint8_t T_ACK = 0xC2;
constexpr uint8_t T_NAK = 0xC3;
constexpr uint8_t T_DATA_CONNECTED = 0x40;
constexpr uint8_t SEQUENCE = 0x3C;

// APCI, 10 Bit (03_03_07 v02.01.01 Table 1 S. 9-10).
constexpr uint16_t A_INDIVIDUAL_ADDRESS_WRITE = 0x0C0;
constexpr uint16_t A_INDIVIDUAL_ADDRESS_READ = 0x100;
constexpr uint16_t A_INDIVIDUAL_ADDRESS_RESPONSE = 0x140;
constexpr uint16_t A_DEVICE_DESCRIPTOR_READ = 0x300; // lower 6 bits: type
constexpr uint16_t A_DEVICE_DESCRIPTOR_RESPONSE = 0x340;
constexpr uint16_t A_RESTART = 0x380;
constexpr uint16_t A_PROPERTY_VALUE_READ = 0x3D5;
constexpr uint16_t A_PROPERTY_VALUE_RESPONSE = 0x3D6;
constexpr uint16_t A_PROPERTY_VALUE_WRITE = 0x3D7;
constexpr uint16_t A_SERIAL_NUMBER_READ = 0x3DC; // A_IndividualAddressSerialNumber_...
constexpr uint16_t A_SERIAL_NUMBER_RESPONSE = 0x3DD;
constexpr uint16_t A_SERIAL_NUMBER_WRITE = 0x3DE;

constexpr uint8_t PRIORITY_SYSTEM = 0x00;
constexpr uint8_t HOP_COUNT = 0x60;
constexpr uint8_t PID_PROGMODE = 54;

uint16_t apci(const TpFields &fields)
{
    return (uint16_t)(((fields._tpdu[0] & 0x03) << 8) | fields._tpdu[1]);
}

void putApci(uint8_t *tpdu, uint16_t value)
{
    tpdu[0] = (uint8_t)(value >> 8);
    tpdu[1] = (uint8_t)value;
}

} // namespace

// ---- Sending ----

void Management::send(const Peer &peer, bool broadcast, uint8_t priority, const uint8_t *tpdu, size_t size)
{
    uint16_t source = _device.address();
    uint16_t destination = broadcast ? 0 : (peer._host ? source : peer._address);

    uint8_t tp[6 + TPDU_MAX + 1] = {
        (uint8_t)(0xB0 | priority),
        (uint8_t)(source >> 8),
        (uint8_t)source,
        (uint8_t)(destination >> 8),
        (uint8_t)destination,
        (uint8_t)((broadcast ? 0x80 : 0x00) | HOP_COUNT | (size - 1)),
    };
    memcpy(tp + 6, tpdu, size);
    _output.respond(tp, tpFinish(tp, 6 + size), peer._host);
}

void Management::sendControl(const Peer &peer, uint8_t tpci)
{
    send(peer, false, PRIORITY_SYSTEM, &tpci, 1);
}

void Management::transmitConnected()
{
    _sentAt = millis();
    _activeAt = _sentAt;
    send(_peer, false, _sentPriority, _sentData, _sentSize);
}

// Reply on the path of the request: numbered within the connection, otherwise connectionless.
void Management::answer(const Peer &peer, bool connected, uint8_t priority, uint8_t *tpdu, size_t size)
{
    if (!connected)
    {
        send(peer, false, priority, tpdu, size);
        return;
    }

    // As long as a reply is unacknowledged there is no second one. A client that keeps asking before gets only T_ACK.
    if (_waiting) return;

    tpdu[0] |= (uint8_t)(T_DATA_CONNECTED | (_sendSequence << 2));
    memcpy(_sentData, tpdu, size);
    _sentSize = (uint8_t)size;
    _sentPriority = priority;
    _repeats = 0;
    _waiting = true;
    transmitConnected();
}

void Management::disconnect()
{
    sendControl(_peer, T_DISCONNECT);
    _open = false;
}

void Management::loop()
{
    if (!_open) return;

    uint32_t now = millis();
    if (_waiting && now - _sentAt >= ACKNOWLEDGE_MS)
    {
        if (_repeats >= REPEAT_MAX) // E18
        {
            disconnect();
            return;
        }
        _repeats++; // E17
        transmitConnected();
    }
    if (now - _activeAt >= CONNECTION_MS) disconnect(); // E16
}

// ---- Receiving ----

bool Management::receive(const uint8_t *tp, bool fromHost)
{
    TpFields fields = tpFields(tp);
    Peer peer = {fields._source, fromHost};

    if (fields.broadcast()) return receiveBroadcast(fields, peer);
    if (fields._group || fields._destination != _device.address()) return false;
    return receiveIndividual(fields, peer);
}

bool Management::accepts(const TpFields &fields) const
{
    if (!fields.broadcast() || fields._length == 0 || (fields._tpdu[0] & 0xFC) != 0) return false;

    const uint8_t *data = fields._tpdu + 2;
    switch (apci(fields))
    {
        case A_INDIVIDUAL_ADDRESS_READ:
            return _device.programmingMode() && fields._length == 1;
        case A_INDIVIDUAL_ADDRESS_WRITE:
            return _device.programmingMode() && fields._length == 3;
        case A_SERIAL_NUMBER_READ:
            return fields._length == 1 + Device::SERIAL_SIZE && memcmp(data, _device.serial(), Device::SERIAL_SIZE) == 0;
        case A_SERIAL_NUMBER_WRITE: // followed by new address and four reserved octets (03_03_07 Figure 14 p. 23)
            return fields._length == 1 + Device::SERIAL_SIZE + 2 + 4 && memcmp(data, _device.serial(), Device::SERIAL_SIZE) == 0;
        default:
            return false;
    }
}

bool Management::receiveBroadcast(const TpFields &fields, const Peer &peer)
{
    if (!accepts(fields)) return false;

    const uint8_t *data = fields._tpdu + 2;
    uint8_t tpdu[TPDU_MAX] = {};
    switch (apci(fields))
    {
        case A_INDIVIDUAL_ADDRESS_READ:
            putApci(tpdu, A_INDIVIDUAL_ADDRESS_RESPONSE);
            send(peer, true, PRIORITY_SYSTEM, tpdu, 2);
            break;

        case A_INDIVIDUAL_ADDRESS_WRITE:
            _device.setAddress((uint16_t)((data[0] << 8) | data[1]));
            _trace.event("address %04X (programming mode)", _device.address());
            break;

        case A_SERIAL_NUMBER_READ: // followed by domain address (TP: 0) and two reserved octets (Figure 13 p. 22)
            putApci(tpdu, A_SERIAL_NUMBER_RESPONSE);
            memcpy(tpdu + 2, _device.serial(), Device::SERIAL_SIZE);
            send(peer, true, PRIORITY_SYSTEM, tpdu, 2 + Device::SERIAL_SIZE + 4);
            break;

        default: // A_SERIAL_NUMBER_WRITE
            data += Device::SERIAL_SIZE;
            _device.setAddress((uint16_t)((data[0] << 8) | data[1]));
            _trace.event("address %04X (serial number)", _device.address());
            break;
    }
    return true;
}

bool Management::receiveIndividual(const TpFields &fields, const Peer &peer)
{
    uint8_t tpci = fields._tpdu[0];
    uint8_t sequence = (uint8_t)((tpci & SEQUENCE) >> 2);

    if (tpci == T_CONNECT)
    {
        if (!_open) // E00, E01
        {
            _open = true;
            _peer = peer;
            _receiveSequence = 0;
            _sendSequence = 0;
            _waiting = false;
            _activeAt = millis();
        }
        else if (!isPeer(peer))
            sendControl(peer, T_DISCONNECT); // A10
        return true;
    }

    // T_Data_Individual: without connection.
    if ((tpci & 0xFC) == 0) return application(fields, peer, false);

    // Everything else belongs to a connection - if it is not ours, then to one of the computer.
    if (!isPeer(peer)) return false;

    if (tpci == T_DISCONNECT) // E02
    {
        _open = false;
        return true;
    }

    if ((tpci & 0xC3) == T_ACK)
    {
        if (!_waiting) return true;
        if (sequence == _sendSequence) // E08
        {
            _waiting = false;
            _sendSequence = (_sendSequence + 1) & 0x0F;
            _activeAt = millis();
        }
        else
            disconnect(); // E09
        return true;
    }

    if ((tpci & 0xC3) == T_NAK)
    {
        if (sequence != _sendSequence) return true; // E11
        if (_waiting && _repeats < REPEAT_MAX)      // E12
        {
            _repeats++;
            transmitConnected();
        }
        else
            disconnect();
        return true;
    }

    if ((tpci & 0xC0) == T_DATA_CONNECTED)
    {
        _activeAt = millis();
        bool expected = sequence == _receiveSequence;
        bool repeated = sequence == ((_receiveSequence - 1) & 0x0F);
        sendControl(peer, (uint8_t)((expected || repeated ? T_ACK : T_NAK) | (sequence << 2))); // E04, E05, E06
        if (!expected) return true;

        _receiveSequence = (_receiveSequence + 1) & 0x0F;
        application(fields, peer, true);
        return true;
    }
    return true; // E27
}

// true: the service belongs here. Replies and unknown services belong to the computer.
bool Management::application(const TpFields &fields, const Peer &peer, bool connected)
{
    if (fields._length == 0) return false;

    const uint8_t *data = fields._tpdu + 2;
    size_t size = (size_t)fields._length - 1;
    uint16_t service = apci(fields);
    uint8_t tpdu[TPDU_MAX] = {};

    if ((service & 0x3C0) == A_DEVICE_DESCRIPTOR_READ)
    {
        if ((service & 0x3F) == 0)
        {
            putApci(tpdu, A_DEVICE_DESCRIPTOR_RESPONSE);
            tpdu[2] = (uint8_t)(TPUSB_MASK >> 8);
            tpdu[3] = (uint8_t)(TPUSB_MASK & 0xFF);
            answer(peer, connected, fields._priority, tpdu, 4);
        }
        else
        {
            // Other types: type 3Fh without data (03_03_07 §3.4.2.1 p. 49).
            putApci(tpdu, A_DEVICE_DESCRIPTOR_RESPONSE | 0x3F);
            answer(peer, connected, fields._priority, tpdu, 2);
        }
        return true;
    }

    // Basic restart, without reply. The device does not really restart: the USB connection over which the order
    // may have come would be lost. Outwardly it is the same - programming mode off (03_05_01
    // §4.3.5: "set to 0 on reset"), connection gone, address stored.
    if (service == A_RESTART)
    {
        _device.setProgrammingMode(false);
        _open = false;
        _trace.event("A_Restart");
        return true;
    }

    if (service != A_PROPERTY_VALUE_READ && service != A_PROPERTY_VALUE_WRITE) return false;
    if (size < 4) return true;

    // Object index | PID | count (4 bits), start index (12 bits) | data (03_03_07 §3.4.4.1 p. 63)
    uint8_t count = data[2] >> 4;
    uint16_t start = (uint16_t)(((data[2] & 0x0F) << 8) | data[3]);

    // Only the device object (index 0): the cEMI server object must not be reachable over the bus (03_05_01
    // §4.7.6.3.3 p. 115). Only programming mode is writable.
    bool writing = service == A_PROPERTY_VALUE_WRITE;
    bool allowed = data[0] == 0 && (!writing || data[1] == PID_PROGMODE);
    if (allowed && writing) allowed = _device.write(OBJECT_DEVICE, data[1], count, start, data + 4, size - 4) == PropertyError::None;

    size_t length = 0;
    if (allowed) allowed = _device.read(OBJECT_DEVICE, data[1], count, start, tpdu + 6, length) == PropertyError::None;

    // Error: count 0, no data (p. 63).
    putApci(tpdu, A_PROPERTY_VALUE_RESPONSE);
    tpdu[2] = data[0];
    tpdu[3] = data[1];
    tpdu[4] = (uint8_t)((allowed ? count << 4 : 0) | (start >> 8));
    tpdu[5] = (uint8_t)start;
    answer(peer, connected, fields._priority, tpdu, 6 + (allowed ? length : 0));
    return true;
}

} // namespace TPUsb
