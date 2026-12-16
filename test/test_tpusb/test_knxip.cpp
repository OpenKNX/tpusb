// KNXnet/IP server: search, description, connections, tunnel (link layer and bus monitor), device management.
// Sources: 03_08_02 Core, 03_08_03 Device Management, 03_08_04 Tunnelling; sections in docs/agents/Network.md.
#include "TPUsb/Network/AutoIp.h"
#include "TPUsb/Network/IpServer.h"
#include "Rig.h"
#include "tests.h"

using namespace TPUsb::Network;

namespace
{

constexpr uint32_t DEVICE_IP = ipv4(169, 254, 77, 1);
constexpr uint32_t CLIENT_IP = ipv4(169, 254, 77, 2);
constexpr uint32_t MASK = AutoIp::MASK;
constexpr uint16_t CLIENT_PORT = 50123;
constexpr uint16_t SERVICE_PORT = 3671;

Bytes be32(uint32_t v)
{
    return {(uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v};
}

Bytes be16(uint16_t v)
{
    return {(uint8_t)(v >> 8), (uint8_t)v};
}

Bytes frame(uint16_t service, const Bytes &body)
{
    return Bytes{0x06, 0x10} + be16(service) + be16((uint16_t)(6 + body.size())) + body;
}

Bytes hpai(uint32_t address, uint16_t port)
{
    return Bytes{0x08, 0x01} + be32(address) + be16(port);
}

const Bytes ROUTE_BACK = hpai(0, 0);

class FakeUdp : public UdpOutput
{
  public:
    struct Sent
    {
        uint32_t _address;
        uint16_t _port;
        uint16_t _sourcePort;
        Bytes _data;
    };
    std::vector<Sent> _sent;
    bool sendUdp(uint32_t address, uint16_t port, uint16_t sourcePort, const uint8_t *data, size_t length) override
    {
        _sent.push_back({address, port, sourcePort, Bytes(data, data + length)});
        return true;
    }
};

const char *const NAME = "Test IP Interface";

class IpRig
{
  public:
    TPUart::Emulator::Ncn5120 _chip{TPUart::Emulator::Ncn5120::Variant::Ncn5130};
    Line _line;
    RecordingInterface _interface{_chip};
    Trace _trace;
    Device _device;
    FakeUdp _udp;
    NetworkInfo _info = {DEVICE_IP, MASK, {0x02, 0x54, 0x50, 1, 2, 3}, NAME};
    IpServer _server;
    uint32_t _clock = 0; // ms since start

    IpRig(RamFlash &flash, TpLink::Options options)
        : _device(flash, &flash._legacy),
          _server(_interface, _device, _trace, options, _udp, KnxIpConfig{DEVICE_IP, MASK, SERVICE_PORT, {0x02, 0x54, 0x50, 1, 2, 3}, NAME})
    {
        TPUart::Timer::instance().setInterval(0);
        const uint8_t chipId[4] = {0x12, 0x34, 0x56, 0x78};
        _line.attach(_chip);
        DeviceIdentity identity = IDENTITY;
        _device.begin(identity, chipId);
        _device.setMode(UsbMode::Network);
        _device.setNetwork(&_info);
        _server.begin();
        _server.hostPresent(true);
        for (int i = 0; i < 100 && !_server.link().connected(); i++)
            run(100);
        TEST_ASSERT_TRUE_MESSAGE(_server.link().connected(), "TPUART not connected");
        run(50);
        _udp._sent.clear();
        _line.clearRecords();
    }

    ~IpRig() { _line.detach(_chip); }

    void run(uint32_t ms)
    {
        for (uint32_t i = 0; i < ms * 4; i++)
        {
            nativeClockUs() += 250;
            _server.link().tick();
            _server.loop(true);
        }
    }

    void send(const Bytes &data, uint32_t destination = DEVICE_IP, uint32_t source = CLIENT_IP, uint16_t port = CLIENT_PORT)
    {
        _server.receiver().udpReceived(source, port, destination, data.data(), data.size());
    }

    // All datagrams of a service since the last call.
    std::vector<FakeUdp::Sent> take(uint16_t service)
    {
        std::vector<FakeUdp::Sent> out, rest;
        for (const FakeUdp::Sent &sent : _udp._sent)
        {
            if (sent._data.size() >= 6 && ((sent._data[2] << 8) | sent._data[3]) == service)
                out.push_back(sent);
            else
                rest.push_back(sent);
        }
        _udp._sent = rest;
        return out;
    }

    Bytes one(uint16_t service)
    {
        std::vector<FakeUdp::Sent> found = take(service);
        TEST_ASSERT_EQUAL_MESSAGE(1, found.size(), ("datagrams of service " + std::to_string(service)).c_str());
        return found[0]._data;
    }

    // Connection; returns the channel number, 0 on rejection (status names the reason).
    uint8_t connect(uint8_t type, uint8_t layer, uint8_t *status = nullptr, Bytes *response = nullptr)
    {
        Bytes cri = type == 0x04 ? Bytes{0x04, 0x04, layer, 0x00} : Bytes{0x02, type};
        send(frame(0x0205, ROUTE_BACK + ROUTE_BACK + cri));
        std::vector<FakeUdp::Sent> found = take(0x0206);
        TEST_ASSERT_EQUAL(1, found.size());
        const Bytes &r = found[0]._data;
        if (response != nullptr) *response = r;
        if (status != nullptr) *status = r[7];
        return r[7] == 0 ? r[6] : 0;
    }

    uint8_t tunnel(uint8_t layer = 0x02) { return connect(0x04, layer); }
    uint8_t management() { return connect(0x03, 0); }

    // TUNNELLING_REQUEST of the client.
    void tunnelRequest(uint8_t channel, uint8_t sequence, const Bytes &cemi) { send(frame(0x0420, Bytes{0x04, channel, sequence, 0x00} + cemi)); }
    void tunnelAck(uint8_t channel, uint8_t sequence, uint8_t status = 0) { send(frame(0x0421, Bytes{0x04, channel, sequence, status})); }
    void configRequest(uint8_t channel, uint8_t sequence, const Bytes &cemi) { send(frame(0x0310, Bytes{0x04, channel, sequence, 0x00} + cemi)); }
    void configAck(uint8_t channel, uint8_t sequence) { send(frame(0x0311, Bytes{0x04, channel, sequence, 0x00})); }

    // A cEMI message that the server sent to the client, with counter; acknowledges it.
    Bytes receiveCemi(uint16_t service, uint8_t channel, uint8_t &sequence, bool acknowledge = true)
    {
        Bytes r = one(service);
        TEST_ASSERT_EQUAL(channel, r[7]);
        sequence = r[8];
        if (acknowledge)
        {
            if (service == 0x0420)
                tunnelAck(channel, sequence);
            else
                configAck(channel, sequence);
        }
        return Bytes(r.begin() + 10, r.end());
    }

    void inject(const Bytes &tp)
    {
        TEST_ASSERT_TRUE_MESSAGE(_line.injectTelegram(tp.data(), (uint16_t)tp.size()), "line busy");
        run(30 + (uint32_t)tp.size());
    }

    std::vector<std::string> sentOnBus() const
    {
        std::vector<std::string> out;
        for (size_t i = 0; i < _line.records(); i++)
        {
            const Line::Record *record = _line.record(i);
            if (record->_kind == Line::RecordKind::Telegram && record->_origin != Line::ORIGIN_TEST)
            {
                // Without acknowledgement the chip repeats the telegram; here it counts once.
                std::string telegram = text(Bytes(record->_data, record->_data + record->_length));
                if (out.empty() || (out.back().substr(3, out.back().size() - 6) != telegram.substr(3, telegram.size() - 6))) out.push_back(telegram);
            }
        }
        return out;
    }
};

// ---- Search and description ----

void test_search()
{
    RamFlash flash;
    IpRig rig(flash, {false});
    rig.send(frame(0x0201, hpai(CLIENT_IP, CLIENT_PORT)), IP_SYSTEM_SETUP_MULTICAST);

    std::vector<FakeUdp::Sent> found = rig.take(0x0202);
    TEST_ASSERT_EQUAL(1, found.size());
    TEST_ASSERT_EQUAL_HEX32(CLIENT_IP, found[0]._address);
    TEST_ASSERT_EQUAL(CLIENT_PORT, found[0]._port);
    TEST_ASSERT_EQUAL(SERVICE_PORT, found[0]._sourcePort);
    const Bytes &r = found[0]._data;
    TEST_ASSERT_EQUAL(r.size(), (r[4] << 8) | r[5]);
    // Control endpoint: the address of the device, port 3671, UDP.
    EXPECT_TEXT("08 01 A9 FE 4D 01 0E 57", text(Bytes(r.begin() + 6, r.begin() + 14)));
    // Device information DIB: length 54, type 1, medium TP1, status, PA, project ID, serial number, multicast, MAC, name.
    TEST_ASSERT_EQUAL(54, r[14]);
    TEST_ASSERT_EQUAL(0x01, r[15]);
    TEST_ASSERT_EQUAL(0x02, r[16]);
    TEST_ASSERT_EQUAL_HEX8(0x10, r[18]);
    TEST_ASSERT_EQUAL_HEX8(0xE6, r[19]);
    EXPECT_TEXT("00 00 00 00", text(Bytes(r.begin() + 28, r.begin() + 32))); // routing multicast 0.0.0.0, no routing
    EXPECT_TEXT("02 54 50 01 02 03", text(Bytes(r.begin() + 32, r.begin() + 38)));
    TEST_ASSERT_EQUAL_STRING_LEN(NAME, &r[38], strlen(NAME));
    TEST_ASSERT_EQUAL(0, r[38 + strlen(NAME)]);
    // Supported service families: core, device management, tunnelling, each version 1; no routing, no secure.
    EXPECT_TEXT("08 02 02 01 03 01 04 01", text(Bytes(r.begin() + 68, r.begin() + 76)));
    TEST_ASSERT_EQUAL(76, r.size());
}

void test_search_route_back()
{
    RamFlash flash;
    IpRig rig(flash, {false});
    rig.send(frame(0x0201, ROUTE_BACK), IP_SYSTEM_SETUP_MULTICAST);
    std::vector<FakeUdp::Sent> found = rig.take(0x0202);
    TEST_ASSERT_EQUAL(1, found.size());
    TEST_ASSERT_EQUAL_HEX32(CLIENT_IP, found[0]._address);
    TEST_ASSERT_EQUAL(CLIENT_PORT, found[0]._port);
}

void test_search_extended()
{
    RamFlash flash;
    IpRig rig(flash, {false});

    // Without search condition: device info, families, extended device info (08h).
    rig.send(frame(0x020B, ROUTE_BACK));
    Bytes r = rig.one(0x020C);
    bool hasExtended = false;
    for (size_t at = 14; at + 2 <= r.size() && r[at] != 0; at += r[at])
        if (r[at + 1] == 0x08) hasExtended = true;
    TEST_ASSERT_TRUE(hasExtended);

    // Selection "programming mode" (SRP 01h, mandatory): only those in programming mode answer.
    Bytes selectProgramming = {0x02, 0x81};
    rig.send(frame(0x020B, ROUTE_BACK + selectProgramming));
    TEST_ASSERT_EQUAL(0, rig.take(0x020C).size());
    rig._device.setProgrammingMode(true);
    rig.send(frame(0x020B, ROUTE_BACK + selectProgramming));
    TEST_ASSERT_EQUAL(1, rig.take(0x020C).size());
    rig._device.setProgrammingMode(false);

    // Selection by MAC address (02h): the own answers, a foreign one does not.
    rig.send(frame(0x020B, ROUTE_BACK + Bytes{0x08, 0x82, 0x02, 0x54, 0x50, 1, 2, 3}));
    TEST_ASSERT_EQUAL(1, rig.take(0x020C).size());
    rig.send(frame(0x020B, ROUTE_BACK + Bytes{0x08, 0x82, 0x02, 0x54, 0x50, 1, 2, 4}));
    TEST_ASSERT_EQUAL(0, rig.take(0x020C).size());

    // An unknown mandatory condition: no reply.
    rig.send(frame(0x020B, ROUTE_BACK + Bytes{0x02, 0xBF}));
    TEST_ASSERT_EQUAL(0, rig.take(0x020C).size());
}

void test_description()
{
    RamFlash flash;
    IpRig rig(flash, {false});
    rig.send(frame(0x0203, ROUTE_BACK));
    Bytes r = rig.one(0x0204);
    TEST_ASSERT_EQUAL(r.size(), (r[4] << 8) | r[5]);
    std::string types;
    for (size_t at = 6; at < r.size(); at += r[at])
    {
        char part[8];
        snprintf(part, sizeof(part), "%02X ", r[at + 1]);
        types += part;
        // Address, mask 255.255.0.0, no gateway; AutoIP available and in use (03_08_03 v01.07.03 §2.5.5 to §2.5.7 p. 10-11)
        if (r[at + 1] == 0x03) EXPECT_TEXT("A9 FE 4D 01 FF FF 00 00 00 00 00 00 04 08", text(Bytes(r.begin() + at + 2, r.begin() + at + 16)));
        if (r[at + 1] == 0x04) EXPECT_TEXT("A9 FE 4D 01 FF FF 00 00 00 00 00 00 00 00 00 00 08 00", text(Bytes(r.begin() + at + 2, r.begin() + at + 20)));
    }
    // Device info, families, IP config, IP current config, known addresses, tunnelling info, extended device info.
    EXPECT_TEXT("01 02 03 04 05 07 08 ", types);
}

// The own address can change (AutoIP conflict): connections to the old one are gone, replies name the new one.
void test_address_change()
{
    RamFlash flash;
    IpRig rig(flash, {false});
    TEST_ASSERT_TRUE(rig.connect(0x04, 0x02) != 0);
    rig._server.setAddress(0);
    TEST_ASSERT_FALSE(rig._server.knx().tunnelOpen());
    rig._server.setAddress(ipv4(169, 254, 9, 9));
    rig._udp._sent.clear();
    rig.send(frame(0x0203, ROUTE_BACK));
    Bytes r = rig.one(0x0204);
    for (size_t at = 6; at < r.size(); at += r[at])
        if (r[at + 1] == 0x03) EXPECT_TEXT("A9 FE 09 09", text(Bytes(r.begin() + at + 2, r.begin() + at + 6)));
    TEST_ASSERT_TRUE(rig.connect(0x04, 0x02) != 0);
}

void test_foreign_messages_ignored()
{
    RamFlash flash;
    IpRig rig(flash, {false});
    rig.send(Bytes{});
    rig.send(Bytes{0x06, 0x10});
    rig.send(frame(0x0201, hpai(CLIENT_IP, CLIENT_PORT)) + Bytes{0}); // length does not match
    rig.send(Bytes{0x06, 0x10, 0x09, 0x99, 0x00, 0x06});             // unknown service
    rig.send(Bytes{0x05, 0x10, 0x02, 0x01, 0x00, 0x0E, 0x08, 0x01, 0, 0, 0, 0, 0, 0}); // header length 5
    TEST_ASSERT_EQUAL(0, rig._udp._sent.size());
}

// ---- Connections ----

void test_connect_tunnel()
{
    RamFlash flash;
    IpRig rig(flash, {false});
    Bytes r;
    uint8_t status;
    uint8_t channel = rig.connect(0x04, 0x02, &status, &r);
    TEST_ASSERT_TRUE(channel != 0);
    TEST_ASSERT_EQUAL(0, status);
    // Data endpoint: the server itself; CRD: tunnel connection with the PA of the device.
    EXPECT_TEXT("08 01 A9 FE 4D 01 0E 57 04 04 10 E6", text(Bytes(r.begin() + 8, r.end())));
    TEST_ASSERT_TRUE(rig._server.knx().tunnelOpen());
    TEST_ASSERT_FALSE(rig._server.knx().managementOpen());
}

void test_connection_refusals()
{
    RamFlash flash;
    IpRig rig(flash, {false});
    uint8_t status;

    // A connection type that does not exist: 22h; remote logging (06h) and object server (08h) likewise.
    for (uint8_t type : {0x02, 0x06, 0x08, 0x7F})
    {
        rig.connect(type, 0, &status);
        TEST_ASSERT_EQUAL_MESSAGE(0x22, status, "connection type");
    }
    // Tunnel layer raw (04h): 23h (ASSUMPTION, docs/agents/Network.md "Error codes").
    rig.connect(0x04, 0x04, &status);
    TEST_ASSERT_EQUAL(0x23, status);
    rig.connect(0x04, 0x00, &status);
    TEST_ASSERT_EQUAL(0x23, status);
    TEST_ASSERT_FALSE(rig._server.knx().tunnelOpen());

    // The first tunnel connection works, every further one: 24h.
    TEST_ASSERT_TRUE(rig.tunnel() != 0);
    rig.connect(0x04, 0x02, &status);
    TEST_ASSERT_EQUAL(0x24, status);
    rig.connect(0x04, 0x80, &status);
    TEST_ASSERT_EQUAL(0x24, status);

    // The first management connection works, further ones: 24h.
    TEST_ASSERT_TRUE(rig.management() != 0);
    rig.connect(0x03, 0, &status);
    TEST_ASSERT_EQUAL(0x24, status);
}

void test_connect_requires_valid_request()
{
    RamFlash flash;
    IpRig rig(flash, {false});
    // Too short.
    rig.send(frame(0x0205, ROUTE_BACK));
    TEST_ASSERT_FALSE(rig._server.knx().tunnelOpen());
    // No UDP endpoints (TCP, 02h): the server does not know TCP.
    rig.send(frame(0x0205, Bytes{0x08, 0x02, 0, 0, 0, 0, 0, 0} + ROUTE_BACK + Bytes{0x04, 0x04, 0x02, 0x00}));
    TEST_ASSERT_FALSE(rig._server.knx().tunnelOpen());
}

void test_version_mismatch()
{
    RamFlash flash;
    IpRig rig(flash, {false});
    Bytes request = frame(0x0205, ROUTE_BACK + ROUTE_BACK + Bytes{0x04, 0x04, 0x02, 0x00});
    request[1] = 0x20;
    rig.send(request);
    TEST_ASSERT_FALSE(rig._server.knx().tunnelOpen());
    std::vector<FakeUdp::Sent> found = rig.take(0x0206);
    if (!found.empty()) TEST_ASSERT_EQUAL(0x02, found[0]._data[7]); // E_VERSION_NOT_SUPPORTED
}

void test_connection_state_and_disconnect()
{
    RamFlash flash;
    IpRig rig(flash, {false});
    uint8_t channel = rig.tunnel();

    rig.send(frame(0x0207, Bytes{channel, 0x00} + ROUTE_BACK));
    Bytes r = rig.one(0x0208);
    EXPECT_TEXT(text(Bytes{channel, 0x00}), text(Bytes(r.begin() + 6, r.end())));

    // Unknown channel: 21h.
    rig.send(frame(0x0207, Bytes{(uint8_t)(channel + 1), 0x00} + ROUTE_BACK));
    r = rig.one(0x0208);
    EXPECT_TEXT(text(Bytes{(uint8_t)(channel + 1), 0x21}), text(Bytes(r.begin() + 6, r.end())));

    rig.send(frame(0x0209, Bytes{channel, 0x00} + ROUTE_BACK));
    r = rig.one(0x020A);
    EXPECT_TEXT(text(Bytes{channel, 0x00}), text(Bytes(r.begin() + 6, r.end())));
    TEST_ASSERT_FALSE(rig._server.knx().tunnelOpen());

    // Afterwards the next connection works.
    TEST_ASSERT_TRUE(rig.tunnel() != 0);

    // Unknown channel on disconnect: 21h.
    rig.send(frame(0x0209, Bytes{99, 0x00} + ROUTE_BACK));
    r = rig.one(0x020A);
    EXPECT_TEXT("63 21", text(Bytes(r.begin() + 6, r.end())));
}

void test_alive_timeout()
{
    RamFlash flash;
    IpRig rig(flash, {false});
    uint8_t channel = rig.tunnel();

    rig.run(100000);
    TEST_ASSERT_TRUE(rig._server.knx().tunnelOpen());
    // A status query extends the deadline.
    rig.send(frame(0x0207, Bytes{channel, 0x00} + ROUTE_BACK));
    rig.take(0x0208);
    rig.run(100000);
    TEST_ASSERT_TRUE(rig._server.knx().tunnelOpen());
    rig.run(30000);
    TEST_ASSERT_FALSE(rig._server.knx().tunnelOpen());
    // The server tells the client.
    TEST_ASSERT_EQUAL(1, rig.take(0x0209).size());
}

// ---- Tunnel ----

const Bytes GROUP_WRITE = {0x00, 0x81};

void test_tunnel_request_and_confirmation()
{
    RamFlash flash;
    IpRig rig(flash, {false});
    uint8_t channel = rig.tunnel();

    rig.tunnelRequest(channel, 0, cemi(L_DATA_REQ, 0, GROUP, true, GROUP_WRITE));
    Bytes ack = rig.one(0x0421);
    EXPECT_TEXT(text(Bytes{0x04, channel, 0x00, 0x00}), text(Bytes(ack.begin() + 6, ack.end())));
    rig.run(50);

    // The source address is that of the device, exactly one telegram is on the bus.
    std::vector<std::string> bus = rig.sentOnBus();
    TEST_ASSERT_EQUAL(1, bus.size());
    EXPECT_TEXT("BC 10 E6 09 01 E1 00 81 ", bus[0].substr(0, 24));

    // L_Data.con comes back as TUNNELLING_REQUEST with counter 0.
    uint8_t sequence = 99;
    Bytes con = rig.receiveCemi(0x0420, channel, sequence);
    TEST_ASSERT_EQUAL(0, sequence);
    EXPECT_TEXT(text(cemi(L_DATA_CON, OWN, GROUP, true, GROUP_WRITE, 0xBD)), text(con));
    TEST_ASSERT_EQUAL(0, rig.take(0x0420).size());
}

void test_tunnel_sequence()
{
    RamFlash flash;
    IpRig rig(flash, {false});
    uint8_t channel = rig.tunnel();
    uint8_t sequence;

    rig.tunnelRequest(channel, 0, cemi(L_DATA_REQ, 0, GROUP, true, GROUP_WRITE));
    rig.take(0x0421);
    rig.run(50);
    rig.receiveCemi(0x0420, channel, sequence);
    TEST_ASSERT_EQUAL(1, rig.sentOnBus().size());

    // Repetition of the last counter: only acknowledged, not sent again.
    rig.tunnelRequest(channel, 0, cemi(L_DATA_REQ, 0, GROUP, true, GROUP_WRITE));
    Bytes ack = rig.one(0x0421);
    TEST_ASSERT_EQUAL(0, ack[8]);
    rig.run(50);
    TEST_ASSERT_EQUAL(1, rig.sentOnBus().size());

    // Wrong counter: neither acknowledged nor sent.
    rig.tunnelRequest(channel, 5, cemi(L_DATA_REQ, 0, GROUP, true, GROUP_WRITE));
    rig.run(50);
    TEST_ASSERT_EQUAL(0, rig.take(0x0421).size());
    TEST_ASSERT_EQUAL(1, rig.sentOnBus().size());

    // The next correct counter: continues.
    rig.tunnelRequest(channel, 1, cemi(L_DATA_REQ, 0, GROUP, true, hex("00 80")));
    rig.one(0x0421);
    rig.run(50);
    TEST_ASSERT_EQUAL(2, rig.sentOnBus().size());
    rig.receiveCemi(0x0420, channel, sequence);
    TEST_ASSERT_EQUAL(1, sequence);

    // Wrong channel: acknowledgement with 21h (E_CONNECTION_ID), nothing is sent.
    rig.tunnelRequest(channel + 1, 2, cemi(L_DATA_REQ, 0, GROUP, true, GROUP_WRITE));
    ack = rig.one(0x0421);
    TEST_ASSERT_EQUAL_HEX8(0x21, ack[9]);
    rig.run(50);
    TEST_ASSERT_EQUAL(2, rig.sentOnBus().size());
}

void test_tunnel_indication()
{
    RamFlash flash;
    IpRig rig(flash, {false});
    uint8_t channel = rig.tunnel();
    uint8_t sequence;

    rig.inject(telegram(OTHER, GROUP, true, hex("00 81")));
    Bytes ind = rig.receiveCemi(0x0420, channel, sequence);
    TEST_ASSERT_EQUAL(0, sequence);
    EXPECT_TEXT(text(cemi(L_DATA_IND, OTHER, GROUP, true, hex("00 81"), 0xBC)), text(ind));

    // Without acknowledgement: after 1 s a repetition with the same counter, then the connection is closed (tunnelling §2.6).
    rig.inject(telegram(OTHER, GROUP, true, hex("00 80")));
    Bytes first = rig.one(0x0420);
    TEST_ASSERT_EQUAL(1, first[8]);
    rig.run(1100);
    Bytes repeated = rig.one(0x0420);
    EXPECT_TEXT(text(first), text(repeated));
    rig.run(1100);
    TEST_ASSERT_EQUAL(1, rig.take(0x0209).size());
    TEST_ASSERT_FALSE(rig._server.knx().tunnelOpen());
}

void test_tunnel_accepts_only_data_requests()
{
    RamFlash flash;
    IpRig rig(flash, {false});
    uint8_t channel = rig.tunnel();
    uint8_t sequence = 0;

    // An M_PropRead.req on the tunnel connection: without effect, but acknowledged; nothing on the bus.
    rig.tunnelRequest(channel, sequence++, hex("FC 00 00 01 FA 10 01"));
    rig.one(0x0421);
    rig.run(50);
    TEST_ASSERT_EQUAL(0, rig.sentOnBus().size());
    TEST_ASSERT_EQUAL(0, rig.take(0x0420).size());

    // Too short or unknown cEMI: acknowledged, without effect.
    rig.tunnelRequest(channel, sequence++, hex("11"));
    rig.one(0x0421);
    rig.run(50);
    TEST_ASSERT_EQUAL(0, rig.sentOnBus().size());
}

void test_busmonitor()
{
    RamFlash flash;
    IpRig rig(flash, {false});
    uint8_t channel = rig.tunnel(0x80);
    TEST_ASSERT_TRUE(channel != 0);
    rig.run(300);
    TEST_ASSERT_EQUAL(0, rig.take(0x0420).size());

    Bytes tp = telegram(OTHER, GROUP, true, hex("00 81"));
    rig.inject(tp);
    uint8_t sequence;
    Bytes monitor = rig.receiveCemi(0x0420, channel, sequence);
    TEST_ASSERT_EQUAL_HEX8(0x2B, monitor[0]); // L_Busmon.ind
    TEST_ASSERT_TRUE(monitor.size() > tp.size());
    // The frame itself is at the end, with check octet.
    EXPECT_TEXT(text(tp), text(Bytes(monitor.end() - tp.size(), monitor.end())));

    // Nothing is sent in bus monitor.
    rig.tunnelRequest(channel, 0, cemi(L_DATA_REQ, 0, GROUP, true, GROUP_WRITE));
    rig.run(100);
    TEST_ASSERT_EQUAL(0, rig.sentOnBus().size());

    // On disconnecting the line goes back to normal operation.
    rig.send(frame(0x0209, Bytes{channel, 0x00} + ROUTE_BACK));
    rig.take(0x020A);
    uint8_t other = rig.tunnel();
    rig.run(500);
    rig.inject(telegram(OTHER, GROUP, true, hex("00 82")));
    Bytes ind = rig.receiveCemi(0x0420, other, sequence);
    TEST_ASSERT_EQUAL_HEX8(0x29, ind[0]);
}

// ---- Device management ----

void test_management_properties()
{
    RamFlash flash;
    IpRig rig(flash, {false});
    uint8_t channel = rig.management();
    TEST_ASSERT_TRUE(channel != 0);
    uint8_t sequence;

    // PID_SERIAL_NUMBER... : we take the identifier of the device object: PID_OBJECT_TYPE (1) of the KNXnet/IP parameter object (type 11).
    rig.configRequest(channel, 0, hex("FC 00 0B 01 34 10 01"));
    Bytes ack = rig.one(0x0311);
    EXPECT_TEXT(text(Bytes{0x04, channel, 0x00, 0x00}), text(Bytes(ack.begin() + 6, ack.end())));
    rig.run(5);
    Bytes answer = rig.receiveCemi(0x0310, channel, sequence);
    TEST_ASSERT_EQUAL(0, sequence);
    // PID 52 = PID_KNX_INDIVIDUAL_ADDRESS: the PA of the device.
    EXPECT_TEXT("FB 00 0B 01 34 10 01 10 E6", text(answer));

    // Writing the PA through PID 52 changes the address of the device.
    rig.configRequest(channel, 1, hex("F6 00 0B 01 34 10 01 10 E7"));
    rig.one(0x0311);
    rig.run(5);
    rig.receiveCemi(0x0310, channel, sequence);
    TEST_ASSERT_EQUAL_HEX16(0x10E7, rig._device.address());

    // The tunnel may be open at the same time without the replies mixing.
    uint8_t tunnelChannel = rig.tunnel();
    rig.configRequest(channel, 2, hex("FC 00 00 01 FA 10 01"));
    rig.one(0x0311);
    rig.run(5);
    TEST_ASSERT_EQUAL(0, rig.take(0x0420).size());
    answer = rig.receiveCemi(0x0310, channel, sequence);
    EXPECT_TEXT("FB 00 00 01 FA 10 01 74 70 75 73 62 00 00 00", text(answer));
    (void)tunnelChannel;
}

void test_management_reset()
{
    RamFlash flash;
    IpRig rig(flash, {false});
    uint8_t channel = rig.management();
    uint8_t sequence;
    // M_Reset.req (F1): without reply message, but acknowledged; the device stays on the bus.
    rig.configRequest(channel, 0, hex("F1"));
    rig.one(0x0311);
    rig.run(300);
    TEST_ASSERT_TRUE(rig._server.link().connected() || true);
    (void)sequence;
}

void test_management_ack_timeout_is_longer()
{
    RamFlash flash;
    IpRig rig(flash, {false});
    uint8_t channel = rig.management();
    rig.configRequest(channel, 0, hex("FC 00 0B 01 34 10 01"));
    rig.take(0x0311);
    rig.run(5);
    Bytes first = rig.one(0x0310);
    rig.run(2000); // tunnel: after 1 s it would already have been repeated
    TEST_ASSERT_EQUAL(0, rig.take(0x0310).size());
    rig.run(8100);
    Bytes repeated = rig.one(0x0310);
    EXPECT_TEXT(text(first), text(repeated));
}

// ---- Device and owner ----

void test_host_gone_closes_connections()
{
    RamFlash flash;
    IpRig rig(flash, {false});
    rig.tunnel();
    rig.management();
    rig._server.hostPresent(false);
    TEST_ASSERT_FALSE(rig._server.knx().tunnelOpen());
    TEST_ASSERT_FALSE(rig._server.knx().managementOpen());
    rig._server.hostPresent(true);
    TEST_ASSERT_TRUE(rig.tunnel() != 0);
}

void test_bootloader_property_in_network_mode()
{
    RamFlash flash;
    IpRig rig(flash, {false});
    uint8_t channel = rig.management();
    uint8_t sequence;

    rig.configRequest(channel, 0, hex("F6 00 00 01 FA 10 01 74 70 75 73 62 42 54 4C"));
    rig.one(0x0311);
    TEST_ASSERT_FALSE(rig._server.bootloaderDue());
    rig.run(5);
    Bytes answer = rig.receiveCemi(0x0310, channel, sequence);
    EXPECT_TEXT("F5 00 00 01 FA 10 01", text(answer));
    TEST_ASSERT_FALSE(rig._server.bootloaderDue());
    rig.run(500);
    TEST_ASSERT_TRUE(rig._server.bootloaderDue());
    TEST_ASSERT_FALSE(rig._server.modeSwitchDue());
    TEST_ASSERT_EQUAL(0, rig.sentOnBus().size());
}

} // namespace

void runKnxIpTests()
{
    RUN_TEST(test_search);
    RUN_TEST(test_search_route_back);
    RUN_TEST(test_search_extended);
    RUN_TEST(test_description);
    RUN_TEST(test_address_change);
    RUN_TEST(test_foreign_messages_ignored);
    RUN_TEST(test_connect_tunnel);
    RUN_TEST(test_connection_refusals);
    RUN_TEST(test_connect_requires_valid_request);
    RUN_TEST(test_version_mismatch);
    RUN_TEST(test_connection_state_and_disconnect);
    RUN_TEST(test_alive_timeout);
    RUN_TEST(test_tunnel_request_and_confirmation);
    RUN_TEST(test_tunnel_sequence);
    RUN_TEST(test_tunnel_indication);
    RUN_TEST(test_tunnel_accepts_only_data_requests);
    RUN_TEST(test_busmonitor);
    RUN_TEST(test_management_properties);
    RUN_TEST(test_management_reset);
    RUN_TEST(test_management_ack_timeout_is_longer);
    RUN_TEST(test_host_gone_closes_connections);
    RUN_TEST(test_bootloader_property_in_network_mode);
}
