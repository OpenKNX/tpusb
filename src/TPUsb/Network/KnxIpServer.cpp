#include "TPUsb/Network/KnxIpServer.h"

#include <Arduino.h>
#include <string.h>

namespace TPUsb
{
namespace Network
{

namespace
{

// services (03_08_01 Overview §5 p. 14-16; summary: docs/agents/Network.md).
constexpr uint16_t SEARCH_REQUEST = 0x0201;
constexpr uint16_t SEARCH_RESPONSE = 0x0202;
constexpr uint16_t DESCRIPTION_REQUEST = 0x0203;
constexpr uint16_t DESCRIPTION_RESPONSE = 0x0204;
constexpr uint16_t CONNECT_REQUEST = 0x0205;
constexpr uint16_t CONNECT_RESPONSE = 0x0206;
constexpr uint16_t CONNECTIONSTATE_REQUEST = 0x0207;
constexpr uint16_t CONNECTIONSTATE_RESPONSE = 0x0208;
constexpr uint16_t DISCONNECT_REQUEST = 0x0209;
constexpr uint16_t DISCONNECT_RESPONSE = 0x020A;
constexpr uint16_t SEARCH_REQUEST_EXTENDED = 0x020B;
constexpr uint16_t SEARCH_RESPONSE_EXTENDED = 0x020C;
constexpr uint16_t DEVICE_CONFIGURATION_REQUEST = 0x0310;
constexpr uint16_t DEVICE_CONFIGURATION_ACK = 0x0311;
constexpr uint16_t TUNNELLING_REQUEST = 0x0420;
constexpr uint16_t TUNNELLING_ACK = 0x0421;

// Error codes (Core Tab. 8 p. 39, Tab. 9 p. 40, Common p. 20; tunnelling §2.2.2).
constexpr uint8_t E_NO_ERROR = 0x00;
constexpr uint8_t E_VERSION_NOT_SUPPORTED = 0x02;
constexpr uint8_t E_CONNECTION_ID = 0x21;
constexpr uint8_t E_CONNECTION_TYPE = 0x22;
constexpr uint8_t E_CONNECTION_OPTION = 0x23;
constexpr uint8_t E_NO_MORE_CONNECTIONS = 0x24;
constexpr uint8_t E_NO_TUNNELLING_ADDRESS = 0x2D;
constexpr uint8_t E_CONNECTION_IN_USE = 0x2E;

constexpr uint8_t VERSION = 0x10;
constexpr uint8_t HEADER_SIZE = 6;
constexpr uint8_t CONNECTION_HEADER_SIZE = 4;

// Connection types and layers (Core Tab. 7 p. 37; tunnelling §2.2).
constexpr uint8_t DEVICE_MGMT_CONNECTION = 0x03;
constexpr uint8_t TUNNEL_CONNECTION = 0x04;
constexpr uint8_t TUNNEL_LINKLAYER = 0x02;
constexpr uint8_t TUNNEL_BUSMONITOR = 0x80;

// Description blocks (Core Tab. 1 p. 23).
constexpr uint8_t DIB_DEVICE_INFO = 0x01;
constexpr uint8_t DIB_SUPP_SVC_FAMILIES = 0x02;
constexpr uint8_t DIB_IP_CONFIG = 0x03;
constexpr uint8_t DIB_IP_CUR_CONFIG = 0x04;
constexpr uint8_t DIB_KNX_ADDRESSES = 0x05;
constexpr uint8_t DIB_TUNNELLING_INFO = 0x07;
constexpr uint8_t DIB_EXTENDED_DEVICE_INFO = 0x08;

constexpr uint8_t MEDIUM_TP1 = 0x02;
constexpr size_t NAME_SIZE = 30;

// Search parameters of the extended search (AN216 / Core §7.6.4 p. 33-35).
constexpr uint8_t SRP_PROGRAMMING_MODE = 0x01;
constexpr uint8_t SRP_MAC_ADDRESS = 0x02;
constexpr uint8_t SRP_SERVICE = 0x03;
constexpr uint8_t SRP_REQUEST_DIBS = 0x04;

constexpr uint16_t SLOT_FREE = 0xFFFF; // bits 15..3 reserved = 1, F, A, U set (Core p. 29-30)
constexpr uint16_t SLOT_USED = 0xFFFE;

uint16_t read16(const uint8_t *p)
{
    return (uint16_t)((p[0] << 8) | p[1]);
}

uint32_t read32(const uint8_t *p)
{
    return ((uint32_t)read16(p) << 16) | read16(p + 2);
}

void write16(uint8_t *p, uint16_t value)
{
    p[0] = (uint8_t)(value >> 8);
    p[1] = (uint8_t)value;
}

void write32(uint8_t *p, uint32_t value)
{
    write16(p, (uint16_t)(value >> 16));
    write16(p + 2, (uint16_t)value);
}

// Endpoint from an HPAI (Core §8.6.2 p. 49): IPv4/UDP; address and port 0 = route back, the reply goes to the sender.
// Only one of the two 0 or another protocol (TCP) is invalid - there is no TCP here.
bool endpoint(const uint8_t *p, uint32_t sender, uint16_t senderPort, uint32_t &address, uint16_t &port)
{
    if (p[0] != 8 || p[1] != 0x01) return false;
    address = read32(p + 2);
    port = read16(p + 6);
    if (address == 0 && port == 0)
    {
        address = sender;
        port = senderPort;
        return true;
    }
    return address != 0 && port != 0;
}

bool isCemiTunnelRequest(uint8_t code)
{
    return code == L_DATA_REQ || code == M_RESET_REQ; // link layer (tunnelling §2.2 p. 8)
}

} // namespace

// ---- Building blocks ----

bool KnxIpServer::reply(uint32_t address, uint16_t port, const uint8_t *frame, size_t length)
{
    if (_udp.sendUdp(address, port, _config._port, frame, length)) return true;
    _dropped++;
    return false;
}

size_t KnxIpServer::header(uint8_t *frame, uint16_t service, size_t total) const
{
    frame[0] = HEADER_SIZE;
    frame[1] = VERSION;
    write16(frame + 2, service);
    write16(frame + 4, (uint16_t)total);
    return HEADER_SIZE;
}

// The control endpoint of this server (Core §8.6.2 p. 49).
size_t KnxIpServer::hpai(uint8_t *out) const
{
    out[0] = 8;
    out[1] = 0x01;
    write32(out + 2, _config._address);
    write16(out + 6, _config._port);
    return 8;
}

// DIB device info (Core §7.5.4.2 p. 24-25), 54 octets.
size_t KnxIpServer::deviceInfo(uint8_t *out) const
{
    memset(out, 0, 54);
    out[0] = 54;
    out[1] = DIB_DEVICE_INFO;
    out[2] = MEDIUM_TP1;
    out[3] = _device.programmingMode() ? 0x01 : 0x00;
    write16(out + 4, _device.address());
    write16(out + 6, 0x0000); // project installation ID: only ETS assigns it, this device is not programmed in a project
    memcpy(out + 8, _device.serial(), Device::SERIAL_SIZE);
    // octets 14-17: routing multicast, 0.0.0.0 = no routing
    memcpy(out + 18, _config._mac, 6);
    strncpy(reinterpret_cast<char *>(out + 24), _config._name, NAME_SIZE);
    return 54;
}

// DIB supported service families (Core §7.5.4.3 p. 26): core, device management, tunnelling, each version 1. Core 2
// required TCP (Core p. 60), and ETS6 then tried it (finding in docs/agents/Network.md).
size_t KnxIpServer::families(uint8_t *out) const
{
    const uint8_t dib[] = {8, DIB_SUPP_SVC_FAMILIES, 0x02, 0x01, 0x03, 0x01, 0x04, 0x01};
    memcpy(out, dib, sizeof(dib));
    return sizeof(dib);
}

// The address comes from AutoIP: assignment method 8, capability bit 2 (03_08_03 v01.07.03 §2.5.6, §2.5.7 p. 10-11; positions Core p. 27).
// Gateway and DHCP server stay 0.
size_t KnxIpServer::ipConfig(uint8_t *out) const
{
    memset(out, 0, 16);
    out[0] = 16;
    out[1] = DIB_IP_CONFIG;
    write32(out + 2, _config._address);
    write32(out + 6, _config._mask);
    out[14] = IP_CAPABILITY_AUTOIP;
    out[15] = IP_ASSIGNMENT_AUTOIP;
    return 16;
}

size_t KnxIpServer::ipCurrentConfig(uint8_t *out) const
{
    memset(out, 0, 20);
    out[0] = 20;
    out[1] = DIB_IP_CUR_CONFIG;
    write32(out + 2, _config._address);
    write32(out + 6, _config._mask);
    out[18] = IP_ASSIGNMENT_AUTOIP;
    return 20;
}

size_t KnxIpServer::addresses(uint8_t *out) const
{
    out[0] = 4;
    out[1] = DIB_KNX_ADDRESSES;
    write16(out + 2, _device.address());
    return 4;
}

// One slot: the address of the device (tunnelling §3.5, Core p. 28-30).
size_t KnxIpServer::tunnellingInfo(uint8_t *out) const
{
    out[0] = 8;
    out[1] = DIB_TUNNELLING_INFO;
    write16(out + 2, MAX_APDU);
    write16(out + 4, _device.address());
    write16(out + 6, _tunnel._open ? SLOT_USED : SLOT_FREE);
    return 8;
}

// Core §7.5.4.9 p. 30-31: medium status bit 0 = communication impossible (bus not there), max. local APDU, mask.
size_t KnxIpServer::extendedInfo(uint8_t *out) const
{
    out[0] = 8;
    out[1] = DIB_EXTENDED_DEVICE_INFO;
    out[2] = _device.mediumAvailable() ? 0x00 : 0x01;
    out[3] = 0;
    write16(out + 4, MAX_APDU);
    write16(out + 6, TPUSB_MASK);
    return 8;
}

size_t KnxIpServer::dib(uint8_t type, uint8_t *out) const
{
    switch (type)
    {
        case DIB_DEVICE_INFO:
            return deviceInfo(out);
        case DIB_SUPP_SVC_FAMILIES:
            return families(out);
        case DIB_IP_CONFIG:
            return ipConfig(out);
        case DIB_IP_CUR_CONFIG:
            return ipCurrentConfig(out);
        case DIB_KNX_ADDRESSES:
            return addresses(out);
        case DIB_TUNNELLING_INFO:
            return tunnellingInfo(out);
        case DIB_EXTENDED_DEVICE_INFO:
            return extendedInfo(out);
        default:
            return 0;
    }
}

// ---- Input ----

void KnxIpServer::udpReceived(uint32_t sourceAddress, uint16_t sourcePort, uint32_t destinationAddress, const uint8_t *data, size_t length)
{
    // Header: length 6, total length matches; otherwise an invalid packet, which is silently discarded (Core §5.1 p. 8, §6.2 p. 15).
    if (length < HEADER_SIZE || data[0] != HEADER_SIZE || read16(data + 4) != length || _cemi == nullptr) return;
    uint16_t service = read16(data + 2);
    const uint8_t *body = data + HEADER_SIZE;
    size_t size = length - HEADER_SIZE;

    // Only search requests belong to the group of the search (224.0.23.12).
    bool multicast = destinationAddress == IP_SYSTEM_SETUP_MULTICAST;
    if (multicast && service != SEARCH_REQUEST && service != SEARCH_REQUEST_EXTENDED) return;

    if (data[1] != VERSION)
    {
        // Answerable only where there is a status field (Core §6.2 p. 15); search and description stay silent.
        uint8_t frame[16];
        size_t at = HEADER_SIZE;
        switch (service)
        {
            case CONNECT_REQUEST:
                header(frame, CONNECT_RESPONSE, 8);
                frame[at++] = 0;
                frame[at++] = E_VERSION_NOT_SUPPORTED;
                break;
            case CONNECTIONSTATE_REQUEST:
            case DISCONNECT_REQUEST:
                if (size < 2) return;
                header(frame, service == DISCONNECT_REQUEST ? DISCONNECT_RESPONSE : CONNECTIONSTATE_RESPONSE, 8);
                frame[at++] = body[0];
                frame[at++] = E_VERSION_NOT_SUPPORTED;
                break;
            case TUNNELLING_REQUEST:
            case DEVICE_CONFIGURATION_REQUEST:
                if (size < CONNECTION_HEADER_SIZE) return;
                header(frame, service == TUNNELLING_REQUEST ? TUNNELLING_ACK : DEVICE_CONFIGURATION_ACK, 10);
                frame[at++] = CONNECTION_HEADER_SIZE;
                frame[at++] = body[1];
                frame[at++] = body[2];
                frame[at++] = E_VERSION_NOT_SUPPORTED;
                break;
            default:
                return;
        }
        frame[1] = VERSION;
        reply(sourceAddress, sourcePort, frame, at);
        return;
    }

    switch (service)
    {
        case SEARCH_REQUEST:
        case SEARCH_REQUEST_EXTENDED:
            search(sourceAddress, sourcePort, body, size, service == SEARCH_REQUEST_EXTENDED);
            break;
        case DESCRIPTION_REQUEST:
            description(sourceAddress, sourcePort, body, size);
            break;
        case CONNECT_REQUEST:
            connect(sourceAddress, sourcePort, body, size);
            break;
        case CONNECTIONSTATE_REQUEST:
            connectionState(sourceAddress, sourcePort, body, size);
            break;
        case DISCONNECT_REQUEST:
            disconnect(sourceAddress, sourcePort, body, size);
            break;
        case TUNNELLING_REQUEST:
            if (size >= CONNECTION_HEADER_SIZE)
            {
                Connection *connection = find(body[1]);
                if (connection != nullptr && !connection->_management)
                    request(*connection, sourceAddress, sourcePort, body, size);
                else
                {
                    uint8_t ack[10];
                    header(ack, TUNNELLING_ACK, sizeof(ack));
                    ack[6] = CONNECTION_HEADER_SIZE;
                    ack[7] = body[1];
                    ack[8] = body[2];
                    ack[9] = E_CONNECTION_ID;
                    reply(sourceAddress, sourcePort, ack, sizeof(ack));
                }
            }
            break;
        case DEVICE_CONFIGURATION_REQUEST:
            if (size >= CONNECTION_HEADER_SIZE)
            {
                Connection *connection = find(body[1]);
                if (connection != nullptr && connection->_management)
                    request(*connection, sourceAddress, sourcePort, body, size);
                else
                {
                    uint8_t ack[10];
                    header(ack, DEVICE_CONFIGURATION_ACK, sizeof(ack));
                    ack[6] = CONNECTION_HEADER_SIZE;
                    ack[7] = body[1];
                    ack[8] = body[2];
                    ack[9] = E_CONNECTION_ID;
                    reply(sourceAddress, sourcePort, ack, sizeof(ack));
                }
            }
            break;
        case TUNNELLING_ACK:
        case DEVICE_CONFIGURATION_ACK:
            if (size >= CONNECTION_HEADER_SIZE)
            {
                Connection *connection = find(body[1]);
                if (connection != nullptr && connection->_management == (service == DEVICE_CONFIGURATION_ACK)) acknowledge(*connection, body, size);
            }
            break;
        default:
            break; // DISCONNECT_RESPONSE to our disconnect, feature services (tunnelling v2) and everything unknown: without reply
    }
}

// SEARCH_REQUEST (Core §7.6 p. 31-32) and SEARCH_REQUEST_EXTENDED (§7.6.4 p. 33-35, AN216): HPAI of the asker, with the
// extended search search parameters follow. The reply comes as unicast to the HPAI.
void KnxIpServer::search(uint32_t address, uint16_t port, const uint8_t *body, size_t length, bool extended)
{
    uint32_t clientAddress;
    uint16_t clientPort;
    if (length < 8 || !endpoint(body, address, port, clientAddress, clientPort)) return;

    uint8_t requested[8];
    size_t requestedCount = 0;
    if (extended)
    {
        size_t at = 8;
        while (at < length)
        {
            size_t size = body[at];
            if (size < 2 || at + size > length) return; // fragmented: invalid
            uint8_t type = body[at + 1] & 0x7F;
            bool mandatory = (body[at + 1] & 0x80) != 0;
            const uint8_t *data = body + at + 2;
            size_t dataSize = size - 2;
            bool known = true;
            if (type == SRP_PROGRAMMING_MODE && size == 2)
            {
                if (!_device.programmingMode()) return;
            }
            else if (type == SRP_MAC_ADDRESS && size == 8)
            {
                if (memcmp(data, _config._mac, 6) != 0) return;
            }
            else if (type == SRP_SERVICE && size == 4)
            {
                // We report all families in version 1 (families()).
                bool supported = (data[0] == 0x02 || data[0] == 0x03 || data[0] == 0x04) && data[1] <= 1;
                if (!supported) return;
            }
            else if (type == SRP_REQUEST_DIBS && size % 2 == 0)
            {
                for (size_t i = 0; i < dataSize && requestedCount < sizeof(requested); i++)
                    if (data[i] != 0) requested[requestedCount++] = data[i];
            }
            else
                known = false;
            if (!known && mandatory) return; // mandatory parameter that we do not know: no reply (Core p. 34)
            at += size;
        }
    }

    uint8_t frame[300];
    size_t at = header(frame, extended ? SEARCH_RESPONSE_EXTENDED : SEARCH_RESPONSE, 0);
    at += hpai(frame + at);
    at += deviceInfo(frame + at);
    at += families(frame + at);
    if (extended)
    {
        // Without a request at least device info, families, extended device info; requested ones are added once each (Core p. 35-36).
        at += extendedInfo(frame + at);
        uint8_t done[8] = {DIB_DEVICE_INFO, DIB_SUPP_SVC_FAMILIES, DIB_EXTENDED_DEVICE_INFO};
        size_t doneCount = 3;
        for (size_t i = 0; i < requestedCount; i++)
        {
            bool already = false;
            for (size_t j = 0; j < doneCount; j++)
                already |= done[j] == requested[i];
            if (already || doneCount >= sizeof(done)) continue;
            size_t size = dib(requested[i], frame + at);
            if (size == 0) continue; // unknown blocks are skipped
            at += size;
            done[doneCount++] = requested[i];
        }
    }
    header(frame, extended ? SEARCH_RESPONSE_EXTENDED : SEARCH_RESPONSE, at);
    reply(clientAddress, clientPort, frame, at);
}

// DESCRIPTION_REQUEST (Core §7.7 p. 36-37). Like real devices also with tunnelling info and extended device info, although
// Core Tab. 4 does not provide them there: clients read slots and max APDU from them.
// ASSUMPTION, not checked against ETS6.
void KnxIpServer::description(uint32_t address, uint16_t port, const uint8_t *body, size_t length)
{
    uint32_t clientAddress;
    uint16_t clientPort;
    if (length < 8 || !endpoint(body, address, port, clientAddress, clientPort)) return;

    uint8_t frame[300];
    size_t at = header(frame, DESCRIPTION_RESPONSE, 0);
    const uint8_t order[] = {DIB_DEVICE_INFO, DIB_SUPP_SVC_FAMILIES, DIB_IP_CONFIG, DIB_IP_CUR_CONFIG, DIB_KNX_ADDRESSES, DIB_TUNNELLING_INFO, DIB_EXTENDED_DEVICE_INFO};
    for (uint8_t type : order)
        at += dib(type, frame + at);
    header(frame, DESCRIPTION_RESPONSE, at);
    reply(clientAddress, clientPort, frame, at);
}

// CONNECT_REQUEST (Core §7.8.1 p. 38-39): HPAI control, HPAI data, CRI. Always replied, to the control endpoint.
void KnxIpServer::connect(uint32_t address, uint16_t port, const uint8_t *body, size_t length)
{
    uint32_t controlAddress, dataAddress;
    uint16_t controlPort, dataPort;
    if (length < 18 || !endpoint(body, address, port, controlAddress, controlPort) || !endpoint(body + 8, address, port, dataAddress, dataPort)) return;
    const uint8_t *cri = body + 16;
    size_t criSize = length - 16;
    if (cri[0] < 2 || cri[0] > criSize) return;

    uint8_t status = E_NO_ERROR;
    bool management = false, busmonitor = false;
    if (cri[1] == DEVICE_MGMT_CONNECTION)
    {
        management = true;
        if (_management._open) status = E_NO_MORE_CONNECTIONS;
    }
    else if (cri[1] == TUNNEL_CONNECTION)
    {
        // Basic (4 octets) or extended CRI (6, with requested address; tunnelling §5.4.3.3.2 p. 26). Raw (04h) and other
        // layers: E_CONNECTION_OPTION as in the conformance tests (TSSH 30106-30108), the specification names E_TUNNELLING_LAYER 29h
        // for it - contradiction, see docs/agents/Network.md.
        if ((cri[0] != 4 && cri[0] != 6) || (cri[2] != TUNNEL_LINKLAYER && cri[2] != TUNNEL_BUSMONITOR))
            status = E_CONNECTION_OPTION;
        else
        {
            busmonitor = cri[2] == TUNNEL_BUSMONITOR;
            if (cri[0] == 6 && read16(cri + 4) != _device.address())
                status = E_NO_TUNNELLING_ADDRESS; // there is only the address of the device
            else if (_tunnel._open)
                status = cri[0] == 6 ? E_CONNECTION_IN_USE : E_NO_MORE_CONNECTIONS;
        }
    }
    else
        status = E_CONNECTION_TYPE;

    uint8_t frame[24];
    size_t at = header(frame, CONNECT_RESPONSE, 0);
    if (status != E_NO_ERROR)
    {
        frame[at++] = 0;
        frame[at++] = status;
        header(frame, CONNECT_RESPONSE, at);
        _trace.event("KNXnet/IP connect refused, status %02X", status);
        reply(controlAddress, controlPort, frame, at);
        return;
    }

    Connection &connection = management ? _management : _tunnel;
    open(connection, management, busmonitor, controlAddress, controlPort, dataAddress, dataPort);
    frame[at++] = connection._channel;
    frame[at++] = E_NO_ERROR;
    at += hpai(frame + at); // data endpoint: the same port
    if (management)
    {
        frame[at++] = 2;
        frame[at++] = DEVICE_MGMT_CONNECTION;
    }
    else
    {
        frame[at++] = 4;
        frame[at++] = TUNNEL_CONNECTION;
        write16(frame + at, _device.address());
        at += 2;
    }
    header(frame, CONNECT_RESPONSE, at);
    reply(controlAddress, controlPort, frame, at);
}

// CONNECTIONSTATE_REQUEST (Core §7.8.3 p. 40): the heartbeat of the client.
void KnxIpServer::connectionState(uint32_t address, uint16_t port, const uint8_t *body, size_t length)
{
    uint32_t clientAddress;
    uint16_t clientPort;
    if (length < 10 || !endpoint(body + 2, address, port, clientAddress, clientPort)) return;

    Connection *connection = find(body[0]);
    if (connection != nullptr) connection->_heardAt = millis();

    uint8_t frame[8];
    header(frame, CONNECTIONSTATE_RESPONSE, sizeof(frame));
    frame[6] = body[0];
    frame[7] = connection != nullptr ? E_NO_ERROR : E_CONNECTION_ID;
    reply(clientAddress, clientPort, frame, sizeof(frame));
}

// DISCONNECT_REQUEST (Core §7.8.5 p. 41): always answered, this ends the connection.
void KnxIpServer::disconnect(uint32_t address, uint16_t port, const uint8_t *body, size_t length)
{
    uint32_t clientAddress;
    uint16_t clientPort;
    if (length < 10 || !endpoint(body + 2, address, port, clientAddress, clientPort)) return;

    Connection *connection = find(body[0]);
    uint8_t frame[8];
    header(frame, DISCONNECT_RESPONSE, sizeof(frame));
    frame[6] = body[0];
    frame[7] = connection != nullptr ? E_NO_ERROR : E_CONNECTION_ID;
    reply(clientAddress, clientPort, frame, sizeof(frame));
    if (connection != nullptr) close(*connection, false, "disconnected by client");
}

// TUNNELLING_REQUEST / DEVICE_CONFIGURATION_REQUEST from the client (tunnelling §2.6.1 p. 31-34, device management §2.3 p. 24-25).
// Expected counter: acknowledge and process. One before it (our ACK was lost): only acknowledge. Otherwise neither;
// the heartbeat deadline keeps running then (Core §5.4).
void KnxIpServer::request(Connection &connection, uint32_t address, uint16_t port, const uint8_t *body, size_t length)
{
    uint8_t sequence = body[2];
    bool expected = sequence == connection._receiveSequence;
    bool repeated = sequence == (uint8_t)(connection._receiveSequence - 1);
    if (body[0] != CONNECTION_HEADER_SIZE || (!expected && !repeated)) return;

    connection._heardAt = millis();
    uint8_t ack[10];
    header(ack, connection._management ? DEVICE_CONFIGURATION_ACK : TUNNELLING_ACK, sizeof(ack));
    ack[6] = CONNECTION_HEADER_SIZE;
    ack[7] = connection._channel;
    ack[8] = sequence;
    ack[9] = E_NO_ERROR;
    reply(address, port, ack, sizeof(ack));
    if (!expected) return;
    connection._receiveSequence++;

    const uint8_t *cemi = body + CONNECTION_HEADER_SIZE;
    size_t size = length - CONNECTION_HEADER_SIZE;
    if (size == 0) return;
    if (connection._management)
    {
        _requester = Requester::Management;
        _cemi->receive(cemi, size);
        _requester = Requester::None;
        syncMode();
    }
    else if (isCemiTunnelRequest(cemi[0]))
    {
        _requester = Requester::Tunnel;
        _cemi->receive(cemi, size);
        _requester = Requester::None;
        syncMode();
    }
}

// TUNNELLING_ACK / DEVICE_CONFIGURATION_ACK for our message. An error status counts like a missing ACK (tunnelling §2.6.1).
void KnxIpServer::acknowledge(Connection &connection, const uint8_t *body, size_t length)
{
    (void)length;
    if (!connection._waiting || body[2] != connection._sendSequence) return;
    connection._heardAt = millis();
    if (body[3] != E_NO_ERROR)
    {
        connection._sentAt = millis() - (connection._management ? MANAGEMENT_ACK_MS : TUNNEL_ACK_MS); // next round immediately
        return;
    }
    connection._sendSequence++;
    connection._waiting = false;
    connection._head = (connection._head + 1) % QUEUE;
    connection._count--;
}

// ---- Connections ----

KnxIpServer::Connection *KnxIpServer::find(uint8_t channel)
{
    if (_tunnel._open && _tunnel._channel == channel) return &_tunnel;
    if (_management._open && _management._channel == channel) return &_management;
    return nullptr;
}

uint8_t KnxIpServer::nextChannel()
{
    do
    {
        _lastChannel++;
    } while (_lastChannel == 0 || (_tunnel._open && _tunnel._channel == _lastChannel) || (_management._open && _management._channel == _lastChannel));
    return _lastChannel;
}

void KnxIpServer::clear(Connection &connection)
{
    connection._head = 0;
    connection._count = 0;
    connection._waiting = false;
    connection._tries = 0;
}

void KnxIpServer::open(Connection &connection, bool management, bool busmonitor, uint32_t controlAddress, uint16_t controlPort, uint32_t dataAddress, uint16_t dataPort)
{
    clear(connection);
    connection._open = true;
    connection._management = management;
    connection._busmonitor = busmonitor;
    connection._channel = nextChannel();
    connection._controlAddress = controlAddress;
    connection._controlPort = controlPort;
    connection._dataAddress = dataAddress;
    connection._dataPort = dataPort;
    connection._receiveSequence = 0; // start value 0 (Core §5.3.4 p. 14)
    connection._sendSequence = 0;
    connection._heardAt = millis();
    _trace.event("KNXnet/IP %s connected, channel %u", management ? "management" : (busmonitor ? "busmonitor" : "tunnel"), connection._channel);
    if (!management) syncMode();
}

void KnxIpServer::close(Connection &connection, bool notify, const char *reason)
{
    if (!connection._open) return;
    if (notify)
    {
        // DISCONNECT_REQUEST to the control endpoint of the client (Core §5.5 p. 14).
        uint8_t frame[16];
        header(frame, DISCONNECT_REQUEST, sizeof(frame));
        frame[6] = connection._channel;
        frame[7] = 0;
        hpai(frame + 8);
        reply(connection._controlAddress, connection._controlPort, frame, sizeof(frame));
    }
    _trace.event("KNXnet/IP %s closed: %s", connection._management ? "management" : "tunnel", reason);
    bool tunnel = !connection._management;
    connection._open = false;
    clear(connection);
    if (tunnel) _cemi->resetSession(true); // operating mode back, orders and an open connection to the own address gone
}

// The operating mode follows the tunnel: bus monitor only for a bus monitor tunnel. Writing PID_COMM_MODE or an
// M_Reset.req over device management must not change it.
void KnxIpServer::syncMode()
{
    _cemi->setCommMode(_tunnel._open && _tunnel._busmonitor ? COMM_MODE_BUSMONITOR : COMM_MODE_LINK);
}

void KnxIpServer::reset()
{
    close(_tunnel, false, "link gone");
    close(_management, false, "link gone");
    _requester = Requester::None;
}

// ---- Output to the client ----

// The ring of a connection takes a message completely or not at all; RESERVE slots remain for replies and confirmations.
bool KnxIpServer::enqueue(Connection &connection, const uint8_t *cemi, size_t length, bool important)
{
    if (!connection._open || length > CEMI_MAX || connection._count + (important ? 0 : RESERVE) >= QUEUE)
    {
        _dropped++;
        return false;
    }
    Entry &entry = connection._queue[(connection._head + connection._count++) % QUEUE];
    entry._length = (uint16_t)length;
    memcpy(entry._data, cemi, length);
    return true;
}

bool KnxIpServer::sendCemi(const uint8_t *cemi, size_t length, bool important)
{
    if (length == 0) return false;
    uint8_t code = cemi[0];
    bool telegram = code == L_DATA_IND || code == L_DATA_CON || code == L_BUSMON_IND;
    if (telegram) return enqueue(_tunnel, cemi, length, important);

    // Management replies belong to the connection that asked.
    if (_requester == Requester::Management) return enqueue(_management, cemi, length, true);
    if (_requester == Requester::Tunnel) return enqueue(_tunnel, cemi, length, true);
    return false;
}

// M_Reset.req: what is still waiting for the client is stale. What is on its way remains, its ACK is still to come.
void KnxIpServer::discardOutput()
{
    Connection &connection = _requester == Requester::Management ? _management : _tunnel;
    size_t keep = connection._waiting ? 1 : 0;
    if (connection._count > keep) connection._count = keep;
}

bool KnxIpServer::transmit(Connection &connection)
{
    Entry &entry = connection._queue[connection._head];
    uint8_t frame[HEADER_SIZE + CONNECTION_HEADER_SIZE + CEMI_MAX];
    size_t total = HEADER_SIZE + CONNECTION_HEADER_SIZE + entry._length;
    header(frame, connection._management ? DEVICE_CONFIGURATION_REQUEST : TUNNELLING_REQUEST, total);
    frame[6] = CONNECTION_HEADER_SIZE;
    frame[7] = connection._channel;
    frame[8] = connection._sendSequence;
    frame[9] = 0;
    memcpy(frame + 10, entry._data, entry._length);
    return reply(connection._dataAddress, connection._dataPort, frame, total);
}

// Only one message is on its way at a time (stop-and-wait). Without ACK it is repeated - the tunnel once after 1 s, device
// management three times after 10 s each (tunnelling §2.6.1 p. 31-34, device management §2.3 p. 25) -, after that the connection is
// closed. The same if no valid frame came from the client for 120 s (Core §5.4 p. 14: the heartbeat failed to appear).
void KnxIpServer::loop()
{
    uint32_t now = millis();
    for (Connection *connection : {&_tunnel, &_management})
    {
        if (!connection->_open) continue;
        if (now - connection->_heardAt >= ALIVE_MS)
        {
            close(*connection, true, "no heartbeat");
            continue;
        }

        if (connection->_waiting)
        {
            uint32_t timeout = connection->_management ? MANAGEMENT_ACK_MS : TUNNEL_ACK_MS;
            uint8_t repeats = connection->_management ? MANAGEMENT_REPEATS : TUNNEL_REPEATS;
            if (now - connection->_sentAt < timeout) continue;
            if (connection->_tries > repeats)
            {
                close(*connection, true, "no acknowledge");
                continue;
            }
            if (transmit(*connection))
            {
                connection->_tries++;
                connection->_sentAt = now;
            }
        }
        else if (connection->_count > 0 && transmit(*connection))
        {
            connection->_waiting = true;
            connection->_tries = 1;
            connection->_sentAt = now;
        }
    }
}

} // namespace Network
} // namespace TPUsb
