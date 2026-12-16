#pragma once
#include <stddef.h>
#include <stdint.h>

namespace TPUsb
{
namespace Network
{

// IPv4 address as a number, most significant octet first (169.254.1.0 = 0xA9FE0100).
constexpr uint32_t ipv4(uint8_t a, uint8_t b, uint8_t c, uint8_t d)
{
    return ((uint32_t)a << 24) | ((uint32_t)b << 16) | ((uint32_t)c << 8) | d;
}

constexpr uint32_t IP_BROADCAST = 0xFFFFFFFF;
constexpr uint32_t IP_SYSTEM_SETUP_MULTICAST = ipv4(224, 0, 23, 12); // KNXnet/IP (03_08_02 v01.06.02 Core p. 50)

// A UDP datagram belongs to whoever occupies the port (KnxIpServer); replies go back through UdpOutput.
class UdpReceiver
{
  public:
    virtual ~UdpReceiver() = default;
    virtual void udpReceived(uint32_t sourceAddress, uint16_t sourcePort, uint32_t destinationAddress, const uint8_t *data, size_t length) = 0;
};

class UdpOutput
{
  public:
    virtual ~UdpOutput() = default;

    // false: no room, nothing sent. Source address is that of the device (or that of the socket of the PC program).
    virtual bool sendUdp(uint32_t destinationAddress, uint16_t destinationPort, uint16_t sourcePort, const uint8_t *data, size_t length) = 0;
};

} // namespace Network
} // namespace TPUsb
