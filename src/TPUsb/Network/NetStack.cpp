#include "TPUsb/Network/NetStack.h"

#include <Arduino.h>
#include <string.h>

namespace TPUsb
{
namespace Network
{

namespace
{

constexpr size_t ETHERNET_HEADER = 14;
constexpr size_t IP_HEADER = 20; // we send without options
constexpr size_t UDP_HEADER = 8;
constexpr uint16_t ETHERTYPE_IP = 0x0800;
constexpr uint16_t ETHERTYPE_ARP = 0x0806;
constexpr size_t ARP_SIZE = 28;
constexpr uint16_t ARP_REQUEST = 1;
constexpr uint16_t ARP_REPLY = 2;
constexpr uint8_t PROTOCOL_ICMP = 1;
constexpr uint8_t PROTOCOL_UDP = 17;
constexpr uint8_t ICMP_ECHO_REQUEST = 8;
constexpr uint8_t ICMP_ECHO_REPLY = 0;
constexpr uint8_t TTL = 64;

const uint8_t BROADCAST_MAC[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

uint16_t read16(const uint8_t *p)
{
    return (uint16_t)((p[0] << 8) | p[1]);
}

uint32_t read32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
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

// Internet checksum (RFC 1071); seed: sum in advance (pseudo header).
uint32_t sum16(const uint8_t *data, size_t length, uint32_t sum = 0)
{
    for (size_t i = 0; i + 1 < length; i += 2)
        sum += (uint32_t)((data[i] << 8) | data[i + 1]);
    if (length & 1) sum += (uint32_t)(data[length - 1] << 8);
    return sum;
}

uint16_t fold(uint32_t sum)
{
    while (sum >> 16)
        sum = (sum & 0xFFFF) + (sum >> 16);
    return (uint16_t)~sum;
}

bool isMulticastMac(const uint8_t *mac)
{
    return (mac[0] & 0x01) != 0;
}

} // namespace

// ---- Room in the output ----

uint8_t *NetStack::allocate(size_t length)
{
    if (length > TX_FRAME_MAX || _txCount >= TX_FRAMES)
    {
        _dropped++;
        return nullptr;
    }
    return _tx[(_txHead + _txCount) % TX_FRAMES]._data;
}

void NetStack::commit(size_t length)
{
    _tx[(_txHead + _txCount) % TX_FRAMES]._length = (uint16_t)length;
    _txCount++;
}

const uint8_t *NetStack::nextFrame(size_t &length) const
{
    if (_txCount == 0) return nullptr;
    length = _tx[_txHead]._length;
    return _tx[_txHead]._data;
}

void NetStack::frameSent()
{
    if (_txCount == 0) return;
    _txHead = (_txHead + 1) % TX_FRAMES;
    _txCount--;
}

// ---- Own address ----

NetStack::NetStack(const uint8_t *mac, Trace &trace) : _trace(trace)
{
    memcpy(_mac, mac, sizeof(_mac));
}

void NetStack::setLink(bool up)
{
    if (up == _link) return;
    _link = up;
    _txHead = 0;
    _txCount = 0;
    _peerKnown = false;
    if (up)
        _autoIp.start(_mac, millis());
    else
        _autoIp.stop();
}

void NetStack::loop()
{
    perform(_autoIp.loop(millis(), _txCount == 0));

    uint32_t address = _autoIp.address();
    if (address == _reportedAddress) return;
    if (address == 0)
        _trace.event("AutoIP address gone");
    else
        _trace.event("AutoIP %lu.%lu.%lu.%lu", (unsigned long)(address >> 24), (unsigned long)((address >> 16) & 0xFF), (unsigned long)((address >> 8) & 0xFF),
                     (unsigned long)(address & 0xFF));
    _reportedAddress = address;
}

void NetStack::perform(AutoIp::Action action)
{
    static const uint8_t UNKNOWN[6] = {};
    if (action == AutoIp::Action::None) return;
    uint32_t address = _autoIp.candidate();
    sendArp(ARP_REQUEST, action == AutoIp::Action::Announce ? address : 0, UNKNOWN, address);
}

// Always to all, replies too: so that a conflict is noticed (RFC 3927 §2.5).
void NetStack::sendArp(uint16_t operation, uint32_t sender, const uint8_t *targetMac, uint32_t target)
{
    uint8_t *frame = allocate(ETHERNET_HEADER + ARP_SIZE);
    if (frame == nullptr) return;
    memcpy(frame, BROADCAST_MAC, 6);
    memcpy(frame + 6, _mac, 6);
    write16(frame + 12, ETHERTYPE_ARP);
    uint8_t *arp = frame + ETHERNET_HEADER;
    write16(arp, 1); // Ethernet
    write16(arp + 2, ETHERTYPE_IP);
    arp[4] = 6;
    arp[5] = 4;
    write16(arp + 6, operation);
    memcpy(arp + 8, _mac, 6);
    write32(arp + 14, sender);
    memcpy(arp + 18, targetMac, 6);
    write32(arp + 24, target);
    commit(ETHERNET_HEADER + ARP_SIZE);
}

// ---- From the computer ----

// Accepted are frames to the own Ethernet address, to all, and to the group of the KNXnet/IP search
// (01:00:5E:00:17:0C = 224.0.23.12, RFC 1112 §6.4). Other groups are none of our business.
void NetStack::receiveFrame(const uint8_t *frame, size_t length)
{
    if (length < ETHERNET_HEADER) return;
    if (length > FRAME_MAX)
    {
        _dropped++;
        return;
    }

    const uint8_t *destination = frame;
    const uint8_t *source = frame + 6;
    if (!isMulticastMac(source) && memcmp(source, _mac, 6) != 0)
    {
        memcpy(_peerMac, source, 6);
        _peerKnown = true;
    }

    uint8_t search[6] = {0x01, 0x00, 0x5E, 0x00, 0x17, 0x0C};
    bool ours = memcmp(destination, _mac, 6) == 0 || memcmp(destination, BROADCAST_MAC, 6) == 0 || memcmp(destination, search, 6) == 0;
    if (!ours) return;

    uint16_t type = read16(frame + 12);
    if (type == ETHERTYPE_ARP)
        receiveArp(frame + ETHERNET_HEADER, length - ETHERNET_HEADER);
    else if (type == ETHERTYPE_IP)
        receiveIp(frame + ETHERNET_HEADER, length - ETHERNET_HEADER);
}

// ARP (RFC 826): the question for our address is answered; we never ask for others, because the computer reports first. Every
// packet also goes to AutoIp, which notices there if someone else uses or wants the address.
void NetStack::receiveArp(const uint8_t *arp, size_t length)
{
    if (length < ARP_SIZE || read16(arp) != 1 || read16(arp + 2) != ETHERTYPE_IP || arp[4] != 6 || arp[5] != 4) return;
    if (memcmp(arp + 8, _mac, 6) == 0) return; // our own packet, looped back
    uint32_t sender = read32(arp + 14);
    uint32_t target = read32(arp + 24);
    bool request = read16(arp + 6) == ARP_REQUEST;

    perform(_autoIp.arpReceived(sender, target, request, millis()));
    if (request && sender != target && _autoIp.address() != 0 && target == _autoIp.address()) sendArp(ARP_REPLY, target, arp + 8, sender);
}

// No option check beyond fragmentation: fragments (more fragments or offset) are discarded, KNXnet/IP
// fits into one frame. We do not check the header checksum: a network card may leave it to the driver.
void NetStack::receiveIp(const uint8_t *ip, size_t length)
{
    if (_autoIp.address() == 0 || length < IP_HEADER || (ip[0] >> 4) != 4) return;
    size_t headerLength = (size_t)(ip[0] & 0x0F) * 4;
    size_t total = read16(ip + 2);
    if (headerLength < IP_HEADER || total < headerLength || total > length) return;
    if ((read16(ip + 6) & 0x3FFF) != 0) return;

    uint8_t protocol = ip[9];
    uint32_t source = read32(ip + 12);
    uint32_t destination = read32(ip + 16);
    bool unicast = destination == _autoIp.address();
    bool broadcast = destination == IP_BROADCAST || destination == subnetBroadcast();
    bool multicast = destination == IP_SYSTEM_SETUP_MULTICAST;
    if (!unicast && !broadcast && !multicast) return;

    const uint8_t *payload = ip + headerLength;
    size_t size = total - headerLength;
    if (protocol == PROTOCOL_UDP)
        receiveUdp(source, destination, payload, size);
    else if (protocol == PROTOCOL_ICMP && unicast)
        receiveIcmp(source, payload, size);
}

void NetStack::receiveUdp(uint32_t source, uint32_t destination, const uint8_t *udp, size_t length)
{
    if (length < UDP_HEADER) return;
    uint16_t sourcePort = read16(udp);
    uint16_t destinationPort = read16(udp + 2);
    size_t size = read16(udp + 4);
    if (size < UDP_HEADER || size > length) return;
    // We do not check the UDP checksum (see receiveIp).

    const uint8_t *data = udp + UDP_HEADER;
    size -= UDP_HEADER;
    if (_receiver != nullptr && destinationPort == _receiverPort && destination != IP_BROADCAST && destination != subnetBroadcast())
        _receiver->udpReceived(source, sourcePort, destination, data, size);
}

// Ping: the reply returns the data (RFC 792). Only up to TX_FRAME_MAX; a larger request stays unanswered.
void NetStack::receiveIcmp(uint32_t source, const uint8_t *icmp, size_t length)
{
    if (length < 8 || icmp[0] != ICMP_ECHO_REQUEST || icmp[1] != 0 || !_peerKnown) return;
    uint8_t reply[TX_FRAME_MAX];
    if (length > sizeof(reply) - ETHERNET_HEADER - IP_HEADER) return;
    memcpy(reply, icmp, length);
    reply[0] = ICMP_ECHO_REPLY;
    write16(reply + 2, 0);
    write16(reply + 2, fold(sum16(reply, length)));
    transmitIp(_peerMac, source, PROTOCOL_ICMP, reply, length);
}

// ---- To the computer ----

bool NetStack::destinationMac(uint32_t destinationAddress, uint8_t *mac) const
{
    if (destinationAddress == IP_BROADCAST || destinationAddress == subnetBroadcast())
    {
        memcpy(mac, BROADCAST_MAC, 6);
        return true;
    }
    if ((destinationAddress >> 28) == 0xE) // group: 01:00:5E and the lower 23 bits (RFC 1112 §6.4)
    {
        mac[0] = 0x01;
        mac[1] = 0x00;
        mac[2] = 0x5E;
        mac[3] = (uint8_t)((destinationAddress >> 16) & 0x7F);
        mac[4] = (uint8_t)(destinationAddress >> 8);
        mac[5] = (uint8_t)destinationAddress;
        return true;
    }
    if (!_peerKnown) return false;
    memcpy(mac, _peerMac, 6);
    return true;
}

bool NetStack::transmitIp(const uint8_t *mac, uint32_t destinationAddress, uint8_t protocol, const uint8_t *payload, size_t length)
{
    size_t total = ETHERNET_HEADER + IP_HEADER + length;
    uint8_t *frame = allocate(total);
    if (frame == nullptr) return false;

    memcpy(frame, mac, 6);
    memcpy(frame + 6, _mac, 6);
    write16(frame + 12, ETHERTYPE_IP);
    uint8_t *ip = frame + ETHERNET_HEADER;
    ip[0] = 0x45;
    ip[1] = 0;
    write16(ip + 2, (uint16_t)(IP_HEADER + length));
    write16(ip + 4, _ipId++);
    write16(ip + 6, 0x4000); // don't fragment
    ip[8] = TTL;
    ip[9] = protocol;
    write16(ip + 10, 0);
    write32(ip + 12, _autoIp.address());
    write32(ip + 16, destinationAddress);
    write16(ip + 10, fold(sum16(ip, IP_HEADER)));
    memcpy(ip + IP_HEADER, payload, length);
    commit(total);
    return true;
}

bool NetStack::sendUdp(uint32_t destinationAddress, uint16_t destinationPort, uint16_t sourcePort, const uint8_t *data, size_t length)
{
    uint8_t mac[6];
    if (_autoIp.address() == 0 || !destinationMac(destinationAddress, mac) || UDP_HEADER + length > TX_FRAME_MAX - ETHERNET_HEADER - IP_HEADER) return false;

    uint8_t udp[TX_FRAME_MAX];
    write16(udp, sourcePort);
    write16(udp + 2, destinationPort);
    write16(udp + 4, (uint16_t)(UDP_HEADER + length));
    write16(udp + 6, 0);
    memcpy(udp + UDP_HEADER, data, length);

    // Checksum over pseudo header and datagram (RFC 768); 0 means "none", so 0 becomes FFFF.
    uint8_t pseudo[12];
    write32(pseudo, _autoIp.address());
    write32(pseudo + 4, destinationAddress);
    pseudo[8] = 0;
    pseudo[9] = PROTOCOL_UDP;
    write16(pseudo + 10, (uint16_t)(UDP_HEADER + length));
    uint16_t check = fold(sum16(udp, UDP_HEADER + length, sum16(pseudo, sizeof(pseudo))));
    write16(udp + 6, check == 0 ? 0xFFFF : check);

    return transmitIp(mac, destinationAddress, PROTOCOL_UDP, udp, UDP_HEADER + length);
}

} // namespace Network
} // namespace TPUsb
