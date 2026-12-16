#pragma once
#include <stddef.h>
#include <stdint.h>

#include "TPUsb/Network/AutoIp.h"
#include "TPUsb/Network/Net.h"
#include "TPUsb/Trace.h"

namespace TPUsb
{
namespace Network
{

// The smallest IP part with which KNXnet/IP can be spoken over the USB network card: Ethernet frames in and
// out, in between ARP, ICMP echo and UDP; the own address comes from AutoIP. Without hardware, without lwIP, without heap, nothing waits.
//
// What it does **not** do: forwarding (no routing, no second interface), TCP, IGMP, DNS, fragments, ICMP errors.
// Datagrams for foreign ports are silently discarded. There is exactly one peer, the computer on USB:
// the stack remembers its Ethernet address from the last frame it received from it.
//
// Everything in the main context (see docs/agents/Architecture.md): the USB layer delivers frames through a ring, no interrupt runs here.
class NetStack : public UdpOutput
{
  public:
    static constexpr size_t FRAME_MAX = 600;    // larger received: discarded. 508 octets of KNXnet/IP (Core p. 15) + 42 header fit.
    static constexpr size_t TX_FRAME_MAX = 400; // larger sent: false. The largest own datagram is about 330 octets.
    static constexpr size_t TX_FRAMES = 8;

  private:
    struct TxFrame
    {
        uint16_t _length;
        uint8_t _data[TX_FRAME_MAX];
    };

    uint8_t _mac[6]; // of the device, this is how it reports in ARP
    Trace &_trace;
    AutoIp _autoIp;
    uint32_t _reportedAddress = 0;
    bool _link = false;
    UdpReceiver *_receiver = nullptr;
    uint16_t _receiverPort = 0;

    uint8_t _peerMac[6] = {};
    bool _peerKnown = false;
    uint16_t _ipId = 0;

    TxFrame _tx[TX_FRAMES];
    size_t _txHead = 0;
    size_t _txCount = 0;
    uint32_t _dropped = 0;

    uint8_t *allocate(size_t length); // nullptr: no room
    void commit(size_t length);
    bool transmitIp(const uint8_t *destinationMac, uint32_t destinationAddress, uint8_t protocol, const uint8_t *payload, size_t length);
    bool destinationMac(uint32_t destinationAddress, uint8_t *mac) const;

    void sendArp(uint16_t operation, uint32_t sender, const uint8_t *targetMac, uint32_t target);
    void perform(AutoIp::Action action);
    uint32_t subnetBroadcast() const { return _autoIp.address() | ~AutoIp::MASK; }

    void receiveArp(const uint8_t *arp, size_t length);
    void receiveIp(const uint8_t *ip, size_t length);
    void receiveUdp(uint32_t source, uint32_t destination, const uint8_t *udp, size_t length);
    void receiveIcmp(uint32_t source, const uint8_t *icmp, size_t length);

  public:
    NetStack(const uint8_t *mac, Trace &trace);

    // The datagram to the port (and to the address of the device or the KNXnet/IP group) goes to receiver.
    void setReceiver(UdpReceiver *receiver, uint16_t port)
    {
        _receiver = receiver;
        _receiverPort = port;
    }

    // The computer is there or gone. With it every waiting frame and its Ethernet address are forgotten, and the search for the own
    // address begins anew (RFC 3927 §2.2: whenever the link comes up).
    void setLink(bool up);

    // The own address, 0 as long as there is none. Without it the device neither answers nor sends anything but ARP probes.
    uint32_t address() const { return _autoIp.address(); }

    void loop();

    // An Ethernet frame from the computer (without checksum).
    void receiveFrame(const uint8_t *frame, size_t length);

    // The next frame to the computer, nullptr if none is waiting. frameSent() takes it out.
    const uint8_t *nextFrame(size_t &length) const;
    void frameSent();

    uint32_t dropped() const { return _dropped; } // frames that found no room

    // UdpOutput
    bool sendUdp(uint32_t destinationAddress, uint16_t destinationPort, uint16_t sourcePort, const uint8_t *data, size_t length) override;
};

} // namespace Network
} // namespace TPUsb
