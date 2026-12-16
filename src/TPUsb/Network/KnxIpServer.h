#pragma once
#include <stddef.h>
#include <stdint.h>

#include "TPUsb/CemiServer.h"
#include "TPUsb/Device.h"
#include "TPUsb/Network/Net.h"
#include "TPUsb/Trace.h"

namespace TPUsb
{
namespace Network
{

// What the server reports about itself. Address and port are in the replies (HPAI), the name in the DIB device info.
struct KnxIpConfig
{
    uint32_t _address;
    uint32_t _mask;
    uint16_t _port;
    uint8_t _mac[6];
    const char *_name; // at most 30 characters
};

// KNXnet/IP server over UDP (03_08_02 Core v01.06.02, 03_08_03 device management, 03_08_04 tunnelling v01.07.01), version 1 of all
// three families, no TCP, no routing, no secure. It sits in place of UsbServer in front of the same CemiServer; whether the
// datagrams come from a USB network card or from a socket of the PC program, it does not know.
//
// Connections: one tunnel (link layer or bus monitor, with the physical address of the device) and one device management
// connection. Further ones are rejected with the matching error code. Everything in the main context, nothing waits.
class KnxIpServer : public UdpReceiver, public CemiOutput
{
  public:
    static constexpr size_t QUEUE = 12;        // cEMI messages per connection
    static constexpr size_t RESERVE = 3;       // of which only for replies and confirmations
    static constexpr size_t CEMI_MAX = 9 + 263; // L_Busmon.ind with additional info and longest frame
    static constexpr uint32_t TUNNEL_ACK_MS = 1000;    // TUNNELLING_REQUEST_TIMEOUT (Core Tab. 18 p. 20, tunnelling §2.6.1)
    static constexpr uint32_t MANAGEMENT_ACK_MS = 10000; // DEVICE_CONFIGURATION_REQUEST_TIMEOUT
    static constexpr uint32_t ALIVE_MS = 120000;         // CONNECTION_ALIVE_TIME
    static constexpr uint8_t TUNNEL_REPEATS = 1;
    static constexpr uint8_t MANAGEMENT_REPEATS = 3;

  private:
    struct Entry
    {
        uint16_t _length;
        uint8_t _data[CEMI_MAX];
    };

    struct Connection
    {
        bool _open = false;
        bool _management = false;
        bool _busmonitor = false;
        uint8_t _channel = 0;
        uint32_t _controlAddress = 0;
        uint16_t _controlPort = 0;
        uint32_t _dataAddress = 0;
        uint16_t _dataPort = 0;
        uint8_t _receiveSequence = 0; // the expected counter
        uint8_t _sendSequence = 0;
        uint32_t _heardAt = 0;

        Entry _queue[QUEUE];
        size_t _head = 0;
        size_t _count = 0;
        bool _waiting = false; // the foremost entry is on its way and waits for its ACK
        uint8_t _tries = 0;
        uint32_t _sentAt = 0;
    };

    enum class Requester : uint8_t
    {
        None,
        Tunnel,
        Management,
    };

    Device &_device;
    UdpOutput &_udp;
    Trace &_trace;
    KnxIpConfig _config;
    CemiServer *_cemi = nullptr;

    Connection _tunnel;
    Connection _management;
    uint8_t _lastChannel = 0;
    Requester _requester = Requester::None;
    uint32_t _dropped = 0;

    // Header and replies
    bool reply(uint32_t address, uint16_t port, const uint8_t *frame, size_t length);
    size_t header(uint8_t *frame, uint16_t service, size_t total) const;
    size_t hpai(uint8_t *out) const;
    size_t deviceInfo(uint8_t *out) const;
    size_t families(uint8_t *out) const;
    size_t ipConfig(uint8_t *out) const;
    size_t ipCurrentConfig(uint8_t *out) const;
    size_t addresses(uint8_t *out) const;
    size_t tunnellingInfo(uint8_t *out) const;
    size_t extendedInfo(uint8_t *out) const;
    size_t dib(uint8_t type, uint8_t *out) const;

    // Services
    void search(uint32_t address, uint16_t port, const uint8_t *body, size_t length, bool extended);
    void description(uint32_t address, uint16_t port, const uint8_t *body, size_t length);
    void connect(uint32_t address, uint16_t port, const uint8_t *body, size_t length);
    void connectionState(uint32_t address, uint16_t port, const uint8_t *body, size_t length);
    void disconnect(uint32_t address, uint16_t port, const uint8_t *body, size_t length);
    void request(Connection &connection, uint32_t address, uint16_t port, const uint8_t *body, size_t length);
    void acknowledge(Connection &connection, const uint8_t *body, size_t length);
    void refuse(uint32_t address, uint16_t port, uint8_t status);

    // Connections
    Connection *find(uint8_t channel);
    void open(Connection &connection, bool management, bool busmonitor, uint32_t controlAddress, uint16_t controlPort, uint32_t dataAddress, uint16_t dataPort);
    void close(Connection &connection, bool notify, const char *reason);
    void clear(Connection &connection);
    bool enqueue(Connection &connection, const uint8_t *cemi, size_t length, bool important);
    bool transmit(Connection &connection);
    void syncMode();
    uint8_t nextChannel();

  public:
    KnxIpServer(Device &device, UdpOutput &udp, Trace &trace, const KnxIpConfig &config) : _device(device), _udp(udp), _trace(trace), _config(config) {}

    // The CemiServer depends on this server as its output, hence added afterwards.
    void attach(CemiServer &cemi) { _cemi = &cemi; }

    void loop();

    void setAddress(uint32_t address) { _config._address = address; }

    // End all connections without notice (USB disconnected, own address lost).
    void reset();

    bool tunnelOpen() const { return _tunnel._open; }
    bool managementOpen() const { return _management._open; }
    bool managementIdle() const { return !_management._open || (_management._count == 0 && !_management._waiting); }
    uint32_t dropped() const { return _dropped; }

    // UdpReceiver
    void udpReceived(uint32_t sourceAddress, uint16_t sourcePort, uint32_t destinationAddress, const uint8_t *data, size_t length) override;

    // CemiOutput
    bool sendCemi(const uint8_t *cemi, size_t length, bool important) override;
    void discardOutput() override;
};

} // namespace Network
} // namespace TPUsb
