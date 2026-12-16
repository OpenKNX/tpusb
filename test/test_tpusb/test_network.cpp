// The mini network: Ethernet, ARP, ICMP echo, UDP and the own address (NetStack, AutoIp), without hardware.
#include <algorithm>
#include <unity.h>

#include "TPUsb/Network/NetStack.h"
#include "Rig.h"
#include "tests.h"

using namespace TPUsb::Network;

namespace
{

constexpr uint32_t CLIENT_IP = ipv4(169, 254, 77, 2);
const uint8_t DEVICE_MAC[6] = {0x02, 0x54, 0x50, 0x01, 0x02, 0x03};
const uint8_t CLIENT_MAC[6] = {0x06, 0x54, 0x50, 0x0A, 0x0B, 0x0C};

Bytes mac(const uint8_t *m)
{
    return Bytes(m, m + 6);
}

Bytes be32(uint32_t v)
{
    return {(uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v};
}

Bytes be16(uint16_t v)
{
    return {(uint8_t)(v >> 8), (uint8_t)v};
}

Bytes ethernet(const Bytes &destination, const Bytes &source, uint16_t type, const Bytes &payload)
{
    return destination + source + be16(type) + payload;
}

Bytes ip(uint32_t source, uint32_t destination, uint8_t protocol, const Bytes &payload, uint16_t fragment = 0)
{
    return Bytes{0x45, 0x00} + be16((uint16_t)(20 + payload.size())) + be16(1) + be16(fragment) + Bytes{0x40, protocol, 0, 0} + be32(source) + be32(destination) + payload;
}

Bytes udp(uint16_t source, uint16_t destination, const Bytes &payload)
{
    return be16(source) + be16(destination) + be16((uint16_t)(8 + payload.size())) + Bytes{0, 0} + payload;
}

Bytes arpRequest(uint32_t who)
{
    return ethernet(fill(6, 0xFF), mac(CLIENT_MAC), 0x0806, Bytes{0, 1, 8, 0, 6, 4, 0, 1} + mac(CLIENT_MAC) + be32(CLIENT_IP) + fill(6, 0) + be32(who));
}

// An ARP packet from another host.
Bytes arp(uint16_t operation, uint32_t sender, uint32_t target, const uint8_t *from = CLIENT_MAC)
{
    return ethernet(fill(6, 0xFF), mac(from), 0x0806, Bytes{0, 1, 8, 0, 6, 4} + be16(operation) + mac(from) + be32(sender) + fill(6, 0) + be32(target));
}

class Capture : public UdpReceiver
{
  public:
    struct Datagram
    {
        uint32_t _source;
        uint16_t _port;
        uint32_t _destination;
        Bytes _data;
    };
    std::vector<Datagram> _received;
    void udpReceived(uint32_t source, uint16_t port, uint32_t destination, const uint8_t *data, size_t length) override
    {
        _received.push_back({source, port, destination, Bytes(data, data + length)});
    }
};

struct NetRig
{
    Trace _trace;
    NetStack _stack{DEVICE_MAC, _trace};
    Capture _capture;

    NetRig() { _stack.setReceiver(&_capture, 3671); }

    // Nobody collects anything meanwhile.
    void run(uint32_t ms)
    {
        for (uint32_t i = 0; i < ms; i++)
        {
            nativeClockUs() += 1000;
            _stack.loop();
        }
    }

    // Runs with a computer until the device has its address, and forgets what happened on the way.
    uint32_t claim()
    {
        _stack.setLink(true);
        for (uint32_t i = 0; i < 70000 && _stack.address() == 0; i++)
        {
            run(1);
            out();
        }
        run(2100); // the second announcement
        out();
        return _stack.address();
    }

    void in(const Bytes &frame) { _stack.receiveFrame(frame.data(), frame.size()); }

    // Everything the device sends.
    std::vector<Bytes> out()
    {
        std::vector<Bytes> frames;
        size_t length;
        while (const uint8_t *frame = _stack.nextFrame(length))
        {
            frames.push_back(Bytes(frame, frame + length));
            _stack.frameSent();
        }
        return frames;
    }
};

uint32_t read32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

void test_arp()
{
    NetRig rig;
    const uint32_t DEVICE_IP = rig.claim();
    rig.in(arpRequest(DEVICE_IP));
    std::vector<Bytes> frames = rig.out();
    TEST_ASSERT_EQUAL(1, frames.size());
    // To all, not only to the asker (RFC 3927 §2.5).
    EXPECT_TEXT("FF FF FF FF FF FF 02 54 50 01 02 03 08 06 00 01 08 00 06 04 00 02 02 54 50 01 02 03 " + text(be32(DEVICE_IP)) + " 06 54 50 0A 0B 0C A9 FE 4D 02",
                text(Bytes(frames[0].begin(), frames[0].begin() + 42)));

    // Foreign addresses the device does not answer.
    rig.in(arpRequest(DEVICE_IP ^ 1));
    TEST_ASSERT_EQUAL(0, rig.out().size());
}

void test_icmp_echo()
{
    NetRig rig;
    const uint32_t DEVICE_IP = rig.claim();
    Bytes echo = Bytes{8, 0, 0, 0, 0x12, 0x34, 0, 1, 'a', 'b', 'c', 'd'};
    // Checksum of the ICMP: not checked on reception, but the reply must be correct.
    rig.in(ethernet(mac(DEVICE_MAC), mac(CLIENT_MAC), 0x0800, ip(CLIENT_IP, DEVICE_IP, 1, echo)));
    std::vector<Bytes> frames = rig.out();
    TEST_ASSERT_EQUAL(1, frames.size());
    const Bytes &f = frames[0];
    TEST_ASSERT_EQUAL_HEX8(0x00, f[34]); // echo reply
    EXPECT_TEXT("61 62 63 64", text(Bytes(f.begin() + 42, f.begin() + 46)));
    TEST_ASSERT_EQUAL_HEX32(DEVICE_IP, read32(&f[26]));
    TEST_ASSERT_EQUAL_HEX32(CLIENT_IP, read32(&f[30]));
    // Sum over the ICMP part gives 0.
    uint32_t sum = 0;
    for (size_t i = 34; i + 1 < f.size(); i += 2)
        sum += (f[i] << 8) | f[i + 1];
    while (sum >> 16)
        sum = (sum & 0xFFFF) + (sum >> 16);
    TEST_ASSERT_EQUAL_HEX32(0xFFFF, sum);

    // The broadcast ping stays unanswered.
    rig.in(ethernet(fill(6, 0xFF), mac(CLIENT_MAC), 0x0800, ip(CLIENT_IP, 0xFFFFFFFF, 1, echo)));
    TEST_ASSERT_EQUAL(0, rig.out().size());
}

void test_udp_in_and_out()
{
    NetRig rig;
    const uint32_t DEVICE_IP = rig.claim();
    Bytes payload = {1, 2, 3, 4, 5};
    rig.in(ethernet(mac(DEVICE_MAC), mac(CLIENT_MAC), 0x0800, ip(CLIENT_IP, DEVICE_IP, 17, udp(50000, 3671, payload))));
    TEST_ASSERT_EQUAL(1, rig._capture._received.size());
    TEST_ASSERT_EQUAL_HEX32(CLIENT_IP, rig._capture._received[0]._source);
    TEST_ASSERT_EQUAL(50000, rig._capture._received[0]._port);
    TEST_ASSERT_EQUAL_HEX32(DEVICE_IP, rig._capture._received[0]._destination);
    EXPECT_TEXT("01 02 03 04 05", text(rig._capture._received[0]._data));

    // Other port: discarded (no ICMP "port unreachable", no further services).
    rig.in(ethernet(mac(DEVICE_MAC), mac(CLIENT_MAC), 0x0800, ip(CLIENT_IP, DEVICE_IP, 17, udp(50000, 53, payload))));
    TEST_ASSERT_EQUAL(1, rig._capture._received.size());
    TEST_ASSERT_EQUAL(0, rig.out().size());

    // Reply: to the MAC from which it was last sent.
    TEST_ASSERT_TRUE(rig._stack.sendUdp(CLIENT_IP, 50000, 3671, payload.data(), payload.size()));
    std::vector<Bytes> frames = rig.out();
    TEST_ASSERT_EQUAL(1, frames.size());
    const Bytes &f = frames[0];
    EXPECT_TEXT("06 54 50 0A 0B 0C 02 54 50 01 02 03 08 00", text(Bytes(f.begin(), f.begin() + 14)));
    TEST_ASSERT_EQUAL(17, f[23]);
    TEST_ASSERT_EQUAL_HEX32(DEVICE_IP, read32(&f[26]));
    TEST_ASSERT_EQUAL_HEX32(CLIENT_IP, read32(&f[30]));
    TEST_ASSERT_EQUAL(0x0E, f[34]);
    TEST_ASSERT_EQUAL(0x57, f[35]); // 3671
    TEST_ASSERT_EQUAL(50000, (f[36] << 8) | f[37]);
    TEST_ASSERT_EQUAL(13, (f[38] << 8) | f[39]);
    EXPECT_TEXT("01 02 03 04 05", text(Bytes(f.begin() + 42, f.end())));
}

void test_multicast_and_fragments()
{
    NetRig rig;
    const uint32_t DEVICE_IP = rig.claim();
    Bytes payload = {9, 9};
    // Search request to 224.0.23.12, MAC 01:00:5E:00:17:0C.
    rig.in(ethernet(Bytes{0x01, 0x00, 0x5E, 0x00, 0x17, 0x0C}, mac(CLIENT_MAC), 0x0800, ip(CLIENT_IP, IP_SYSTEM_SETUP_MULTICAST, 17, udp(50000, 3671, payload))));
    TEST_ASSERT_EQUAL(1, rig._capture._received.size());
    TEST_ASSERT_EQUAL_HEX32(IP_SYSTEM_SETUP_MULTICAST, rig._capture._received[0]._destination);

    // Other multicast group: not accepted.
    rig.in(ethernet(Bytes{0x01, 0x00, 0x5E, 0x00, 0x00, 0xFB}, mac(CLIENT_MAC), 0x0800, ip(CLIENT_IP, ipv4(224, 0, 0, 251), 17, udp(50000, 3671, payload))));
    TEST_ASSERT_EQUAL(1, rig._capture._received.size());

    // Fragments and foreign destination addresses: discarded.
    rig.in(ethernet(mac(DEVICE_MAC), mac(CLIENT_MAC), 0x0800, ip(CLIENT_IP, DEVICE_IP, 17, udp(50000, 3671, payload), 0x2000)));
    rig.in(ethernet(mac(DEVICE_MAC), mac(CLIENT_MAC), 0x0800, ip(CLIENT_IP, DEVICE_IP, 17, udp(50000, 3671, payload), 0x0010)));
    rig.in(ethernet(mac(DEVICE_MAC), mac(CLIENT_MAC), 0x0800, ip(CLIENT_IP, ipv4(8, 8, 8, 8), 17, udp(50000, 3671, payload))));
    TEST_ASSERT_EQUAL(1, rig._capture._received.size());

    // Frame to a foreign MAC (not broadcast, not multicast): ignored.
    rig.in(ethernet(Bytes{2, 2, 2, 2, 2, 2}, mac(CLIENT_MAC), 0x0800, ip(CLIENT_IP, DEVICE_IP, 17, udp(50000, 3671, payload))));
    TEST_ASSERT_EQUAL(1, rig._capture._received.size());

    // Too short, too long: discarded without crash.
    rig.in(Bytes{1, 2, 3});
    rig.in(fill(NetStack::FRAME_MAX + 1, 0));
    TEST_ASSERT_EQUAL(0, rig.out().size());
}

void test_tx_queue_full()
{
    NetRig rig;
    const uint32_t DEVICE_IP = rig.claim();
    Bytes payload(100, 7);
    rig.in(arpRequest(DEVICE_IP));
    rig.out();
    size_t accepted = 0;
    for (size_t i = 0; i < NetStack::TX_FRAMES + 4; i++)
        if (rig._stack.sendUdp(CLIENT_IP, 50000, 3671, payload.data(), payload.size())) accepted++;
    TEST_ASSERT_EQUAL(NetStack::TX_FRAMES, accepted);
    TEST_ASSERT_TRUE(rig._stack.dropped() >= 4);
    TEST_ASSERT_EQUAL(NetStack::TX_FRAMES, rig.out().size());

    // Too large: rejected.
    Bytes big(NetStack::TX_FRAME_MAX, 1);
    TEST_ASSERT_FALSE(rig._stack.sendUdp(CLIENT_IP, 50000, 3671, big.data(), big.size()));
}

// ---- AutoIP (RFC 3927) ----

struct Timed
{
    uint32_t _at; // ms since the link came up
    Bytes _frame;
};

uint32_t senderOf(const Bytes &frame) { return read32(&frame[28]); }
uint32_t targetOf(const Bytes &frame) { return read32(&frame[38]); }
bool isProbe(const Bytes &frame) { return frame[13] == 0x06 && frame[21] == 1 && senderOf(frame) == 0; }
bool isAnnouncement(const Bytes &frame) { return frame[13] == 0x06 && frame[21] == 1 && senderOf(frame) != 0 && senderOf(frame) == targetOf(frame); }

// Runs the device and collects with time what it sends.
std::vector<Timed> watch(NetRig &rig, uint32_t ms)
{
    std::vector<Timed> all;
    for (uint32_t i = 0; i < ms; i++)
    {
        rig.run(1);
        for (const Bytes &frame : rig.out())
            all.push_back({i, frame});
    }
    return all;
}

// Runs until the first probe is out and returns the address it asks for.
uint32_t firstProbe(NetRig &rig, uint32_t ms = 1100)
{
    for (uint32_t i = 0; i < ms; i++)
    {
        rig.run(1);
        for (const Bytes &frame : rig.out())
            if (isProbe(frame)) return targetOf(frame);
    }
    return 0;
}

void test_autoip_probes_then_announces()
{
    NetRig rig;
    TEST_ASSERT_EQUAL(0, watch(rig, 5000).size()); // without a link nothing happens
    rig._stack.setLink(true);
    std::vector<Timed> all = watch(rig, 15000);
    TEST_ASSERT_EQUAL(5, all.size()); // three probes, two announcements, then silence

    uint32_t address = rig._stack.address();
    TEST_ASSERT_TRUE(address >= ipv4(169, 254, 1, 0) && address <= ipv4(169, 254, 254, 255));
    for (size_t i = 0; i < 5; i++)
    {
        const Bytes &f = all[i]._frame;
        EXPECT_TEXT("FF FF FF FF FF FF 02 54 50 01 02 03 08 06 00 01 08 00 06 04 00 01 02 54 50 01 02 03", text(Bytes(f.begin(), f.begin() + 28)));
        TEST_ASSERT_EQUAL_HEX32(address, targetOf(f));
        TEST_ASSERT_TRUE(i < 3 ? isProbe(f) : isAnnouncement(f));
    }
    TEST_ASSERT_TRUE(all[0]._at <= 1001);
    for (size_t i = 1; i < 3; i++)
        TEST_ASSERT_TRUE(all[i]._at - all[i - 1]._at >= 1000 && all[i]._at - all[i - 1]._at <= 2001);
    TEST_ASSERT_TRUE(all[3]._at - all[2]._at >= 2000);
    TEST_ASSERT_TRUE(all[4]._at - all[3]._at >= 2000);

    // Unplugged: address gone. Plugged in again: the same one, after probing again.
    rig._stack.setLink(false);
    TEST_ASSERT_EQUAL_HEX32(0, rig._stack.address());
    rig._stack.setLink(true);
    TEST_ASSERT_EQUAL_HEX32(0, rig._stack.address());
    TEST_ASSERT_EQUAL_HEX32(address, rig.claim());
}

// As long as the address is not certain, the device neither answers nor accepts anything under it.
void test_autoip_silent_until_claimed()
{
    NetRig rig;
    rig._stack.setLink(true);
    uint32_t candidate = firstProbe(rig);
    TEST_ASSERT_TRUE(candidate != 0);
    rig.in(arp(1, CLIENT_IP, candidate)); // a question, not a conflict
    rig.in(ethernet(mac(DEVICE_MAC), mac(CLIENT_MAC), 0x0800, ip(CLIENT_IP, candidate, 17, udp(50000, 3671, {1}))));
    rig.in(ethernet(Bytes{0x01, 0x00, 0x5E, 0x00, 0x17, 0x0C}, mac(CLIENT_MAC), 0x0800, ip(CLIENT_IP, IP_SYSTEM_SETUP_MULTICAST, 17, udp(50000, 3671, {1}))));
    TEST_ASSERT_EQUAL(0, rig.out().size());
    TEST_ASSERT_EQUAL(0, rig._capture._received.size());
    uint8_t data = 1;
    TEST_ASSERT_FALSE(rig._stack.sendUdp(CLIENT_IP, 50000, 3671, &data, 1));
    TEST_ASSERT_EQUAL_HEX32(candidate, rig.claim());
}

// Probes that the computer does not collect yet (card not activated) prove nothing: the search does not go on without it.
void test_autoip_waits_for_the_computer()
{
    NetRig rig;
    rig._stack.setLink(true);
    rig.run(60000);
    TEST_ASSERT_EQUAL_HEX32(0, rig._stack.address());
    TEST_ASSERT_EQUAL(1, rig.out().size());
    uint32_t before = millis();
    TEST_ASSERT_TRUE(rig.claim() != 0);
    TEST_ASSERT_TRUE(millis() - before >= 4000);
}

void test_autoip_conflict_while_probing()
{
    // The address is taken (reply), in use (request) or wanted by another host as well (probe).
    for (int kind = 0; kind < 3; kind++)
    {
        NetRig rig;
        rig._stack.setLink(true);
        uint32_t taken = firstProbe(rig);
        rig.in(kind == 0 ? arp(2, taken, CLIENT_IP) : kind == 1 ? arp(1, taken, CLIENT_IP) : arp(1, 0, taken));
        uint32_t address = rig.claim();
        TEST_ASSERT_TRUE(address != 0);
        TEST_ASSERT_TRUE(address != taken);
    }

    // The own probe looped back is no conflict.
    NetRig rig;
    rig._stack.setLink(true);
    uint32_t candidate = firstProbe(rig);
    rig.in(arp(1, 0, candidate, DEVICE_MAC));
    TEST_ASSERT_EQUAL_HEX32(candidate, rig.claim());
}

// After ten conflicts at most one new address per minute (RFC 3927 §2.2.1).
void test_autoip_conflict_rate_limit()
{
    NetRig rig;
    rig._stack.setLink(true);
    for (int i = 0; i < 10; i++)
    {
        uint32_t taken = firstProbe(rig);
        TEST_ASSERT_TRUE(taken != 0);
        rig.in(arp(2, taken, CLIENT_IP));
    }
    TEST_ASSERT_EQUAL(0, watch(rig, 59000).size());
    TEST_ASSERT_TRUE(firstProbe(rig, 2000) != 0);
}

// Once claimed: defend it once, give it up if the other host insists within 10 s (RFC 3927 §2.5 b).
void test_autoip_defends_then_gives_up()
{
    NetRig rig;
    uint32_t address = rig.claim();
    rig.in(arp(1, address, CLIENT_IP));
    std::vector<Bytes> frames = rig.out();
    TEST_ASSERT_EQUAL(1, frames.size());
    TEST_ASSERT_TRUE(isAnnouncement(frames[0]));
    TEST_ASSERT_EQUAL_HEX32(address, rig._stack.address());

    rig.run(10001); // long ago: defended again
    rig.in(arp(2, address, CLIENT_IP));
    TEST_ASSERT_EQUAL(1, rig.out().size());
    TEST_ASSERT_EQUAL_HEX32(address, rig._stack.address());

    rig.run(5000);
    rig.in(arp(2, address, CLIENT_IP));
    TEST_ASSERT_EQUAL_HEX32(0, rig._stack.address());
    uint32_t other = rig.claim();
    TEST_ASSERT_TRUE(other != 0 && other != address);

    // Another host that only probes for the address learns from the normal reply that it is taken.
    rig.in(arp(1, 0, other));
    frames = rig.out();
    TEST_ASSERT_EQUAL(1, frames.size());
    TEST_ASSERT_EQUAL(2, frames[0][21]);
    TEST_ASSERT_EQUAL_HEX32(other, senderOf(frames[0]));
    TEST_ASSERT_EQUAL_HEX32(other, rig._stack.address());
}

void test_autoip_differs_between_devices()
{
    std::vector<uint32_t> seen;
    for (int i = 0; i < 2000; i++)
    {
        uint8_t other[6] = {0x02, 0x54, 0x50, 0, (uint8_t)(i >> 8), (uint8_t)i};
        AutoIp autoIp;
        autoIp.start(other, 0);
        uint32_t address = autoIp.candidate();
        TEST_ASSERT_TRUE(address >= ipv4(169, 254, 1, 0) && address <= ipv4(169, 254, 254, 255));
        seen.push_back(address);
    }
    std::sort(seen.begin(), seen.end());
    size_t distinct = (size_t)(std::unique(seen.begin(), seen.end()) - seen.begin());
    TEST_ASSERT_TRUE(distinct > 1900); // 2000 of 65024 at random: about 30 coincide
}

// The device is no DHCP server: a computer asking for an address gets no answer and takes one by AutoIP itself.
void test_no_dhcp()
{
    NetRig rig;
    rig.claim();
    Bytes discover = Bytes{1, 1, 6, 0, 0x12, 0x34, 0x56, 0x78, 0, 0, 0x80, 0} + fill(16, 0) + mac(CLIENT_MAC) + fill(202, 0) + Bytes{0x63, 0x82, 0x53, 0x63, 53, 1, 1, 0xFF};
    rig.in(ethernet(fill(6, 0xFF), mac(CLIENT_MAC), 0x0800, ip(0, 0xFFFFFFFF, 17, udp(68, 67, discover))));
    TEST_ASSERT_EQUAL(0, rig.out().size());
}

} // namespace

void runNetworkTests()
{
    RUN_TEST(test_arp);
    RUN_TEST(test_icmp_echo);
    RUN_TEST(test_udp_in_and_out);
    RUN_TEST(test_multicast_and_fragments);
    RUN_TEST(test_tx_queue_full);
    RUN_TEST(test_autoip_probes_then_announces);
    RUN_TEST(test_autoip_silent_until_claimed);
    RUN_TEST(test_autoip_waits_for_the_computer);
    RUN_TEST(test_autoip_conflict_while_probing);
    RUN_TEST(test_autoip_conflict_rate_limit);
    RUN_TEST(test_autoip_defends_then_gives_up);
    RUN_TEST(test_autoip_differs_between_devices);
    RUN_TEST(test_no_dhcp);
}
