// Reception from the USB network card: the real NCM class of TinyUSB (class/net/ncm_device.c, compiled on the PC) with
// an emulated usbd and our ring (NetRing). The callback tud_network_recv_cb is wired here as in UsbPort.cpp.
// Found the bug that reception stalled after the first datagram of an NTB with several.
#include "TPUsb/Network/NetRing.h"
#include "Rig.h"
#include "tests.h"

#ifdef NCM_SRC

extern "C"
{
bool tud_network_recv_cb(const uint8_t *src, uint16_t size);
uint16_t tud_network_xmit_cb(uint8_t *dst, void *ref, uint16_t arg);
void netd_init(void);
uint16_t netd_open(uint8_t rhport, const uint8_t *itf_desc, uint16_t max_len);
bool netd_xfer_cb(uint8_t rhport, uint8_t ep_addr, int result, uint32_t xferred_bytes);
void tud_network_recv_renew(void);
bool netd_control_xfer_cb(uint8_t, uint8_t, const void *);
}

namespace
{

constexpr uint8_t EP_OUT = 0x01;
constexpr uint8_t EP_IN = 0x81;
constexpr uint8_t EP_NOTIF = 0x82;

// The emulated USB layer: one OUT endpoint to which the class gives a buffer.
uint8_t *g_pending = nullptr; // buffer of the running OUT transfer
bool g_outBusy = false;
bool g_renewInCallback = true; // false: the state before the fix

TPUsb::Network::NetRing *g_ring = nullptr;

void noRenew() {}

} // namespace

extern "C"
{
bool usbd_edpt_open(uint8_t, const void *) { return true; }

bool usbd_open_edpt_pair(uint8_t, const uint8_t *desc, uint8_t count, uint8_t, uint8_t *out, uint8_t *in)
{
    for (uint8_t i = 0; i < count; i++)
    {
        uint8_t address = desc[i * 7 + 2];
        if (address & 0x80) *in = address; else *out = address;
    }
    return true;
}

bool usbd_edpt_xfer(uint8_t, uint8_t address, uint8_t *buffer, uint16_t)
{
    if (address == EP_OUT)
    {
        g_pending = buffer;
        g_outBusy = true;
    }
    return true;
}

bool usbd_edpt_busy(uint8_t, uint8_t address) { return address == EP_OUT && g_outBusy; }
bool tud_control_xfer(uint8_t, const void *, void *, uint16_t) { return true; }
bool tud_control_status(uint8_t, const void *) { return true; }
int tud_speed_get(void) { return 1; }

bool tud_network_recv_cb(const uint8_t *src, uint16_t size)
{
    return g_ring->receive(src, size, g_renewInCallback ? tud_network_recv_renew : noRenew);
}

uint16_t tud_network_xmit_cb(uint8_t *dst, void *ref, uint16_t arg)
{
    memcpy(dst, ref, arg);
    return arg;
}
}

namespace
{

using TPUsb::Network::NetRing;

// Description of the NCM device starting at the control interface (like TUD_CDC_NCM_DESCRIPTOR, without IAD).
const uint8_t NCM_DESCRIPTOR[] = {
    9, 4, 0, 0, 1, 2, 0x0D, 0, 0,                         // control interface
    5, 0x24, 0x00, 0x10, 0x01,                           // CS: header
    7, 5, EP_NOTIF, 3, 0x40, 0x00, 10,                   // endpoint notifications
    9, 4, 1, 0, 0, 0x0A, 0, 1, 0,                        // data, alt 0
    9, 4, 1, 1, 2, 0x0A, 0, 1, 0,                        // data, alt 1
    7, 5, EP_OUT, 2, 0x40, 0x00, 0,                      // endpoint OUT
    7, 5, EP_IN, 2, 0x40, 0x00, 0,                       // endpoint IN
};

void le16(Bytes &b, uint16_t v) { b.push_back((uint8_t)v); b.push_back((uint8_t)(v >> 8)); }
void le32(Bytes &b, uint32_t v) { le16(b, (uint16_t)v); le16(b, (uint16_t)(v >> 16)); }

// NTB (16 bit): header, NDP with references, then the datagrams each at multiples of 4.
Bytes ntb(const std::vector<Bytes> &datagrams, size_t terminators = 1)
{
    size_t ndpLength = 8 + 4 * (datagrams.size() + terminators);
    Bytes payload;
    std::vector<uint16_t> index;
    size_t at = 12 + ndpLength;
    for (const Bytes &d : datagrams)
    {
        index.push_back((uint16_t)at);
        payload = payload + d;
        size_t pad = (4 - (d.size() & 3)) & 3;
        payload = payload + Bytes(pad, 0);
        at += d.size() + pad;
    }
    Bytes out;
    le32(out, 0x484D434E);
    le16(out, 12);
    le16(out, 0);
    le16(out, (uint16_t)at);
    le16(out, 12);
    le32(out, 0x304D434E);
    le16(out, (uint16_t)ndpLength);
    le16(out, 0);
    for (size_t i = 0; i < datagrams.size(); i++)
    {
        le16(out, index[i]);
        le16(out, (uint16_t)datagrams[i].size());
    }
    for (size_t i = 0; i < terminators; i++)
        le32(out, 0);
    return out + payload;
}

Bytes datagram(size_t size, uint8_t mark)
{
    Bytes d(size, mark);
    d[0] = mark;
    return d;
}

// Test rig: open the class, set alt 1 (this starts the first transfer).
struct NcmRig
{
    NetRing _ring;
    std::vector<Bytes> _frames; // what the main loop read from the ring

    explicit NcmRig(bool renewInCallback = true)
    {
        g_ring = &_ring;
        g_renewInCallback = renewInCallback;
        g_pending = nullptr;
        g_outBusy = false;
        netd_init();
        TEST_ASSERT_TRUE(netd_open(0, NCM_DESCRIPTOR, sizeof(NCM_DESCRIPTOR)) > 0);
        setAlternate1();
    }

    void setAlternate1()
    {
        // SET_INTERFACE, alt 1 on the data interface (standard request, interface recipient)
        struct Request { uint8_t _type, _request; uint16_t _value, _index, _length; } request = {0x01, 0x0B, 1, 1, 0};
        TEST_ASSERT_TRUE(netd_control_xfer_cb(0, 1, &request));
    }

    bool readyForNtb() const { return g_outBusy; }

    // The class has received the NTB.
    void deliver(const Bytes &block)
    {
        TEST_ASSERT_TRUE_MESSAGE(g_outBusy, "class did not start a reception");
        memcpy(g_pending, block.data(), block.size());
        g_outBusy = false;
        netd_xfer_cb(0, EP_OUT, 0, (uint32_t)block.size());
    }

    // Like the main loop: empty the ring, make up for the continued reading, until nothing more comes.
    void drain()
    {
        for (int round = 0; round < 50; round++)
        {
            if (_ring.resumeNeeded()) tud_network_recv_renew();
            size_t length;
            const uint8_t *frame = _ring.front(length);
            if (frame == nullptr) return;
            _frames.push_back(Bytes(frame, frame + length));
            _ring.pop();
        }
    }
};

void test_ntbs_with_several_datagrams()
{
    NcmRig rig;
    for (size_t count : {1u, 3u, 6u})
    {
        std::vector<Bytes> sent;
        for (size_t i = 0; i < count; i++)
            sent.push_back(datagram(40 + i * 7 + count, (uint8_t)(count * 16 + i)));
        rig._frames.clear();
        rig.deliver(ntb(sent));
        rig.drain();
        char message[40];
        snprintf(message, sizeof(message), "NTB with %u datagrams", (unsigned)count);
        TEST_ASSERT_EQUAL_MESSAGE(count, rig._frames.size(), message);
        for (size_t i = 0; i < count; i++)
            EXPECT_TEXT(text(sent[i]), text(rig._frames[i]));
        TEST_ASSERT_TRUE_MESSAGE(rig.readyForNtb(), "the next NTB cannot be received");
    }
}

void test_frames_arrive_without_main_loop()
{
    // Even without the main loop in between, after the NTB everything is in the ring and reception continues.
    NcmRig rig;
    rig.deliver(ntb({datagram(60, 1), datagram(61, 2), datagram(62, 3)}));
    TEST_ASSERT_TRUE(rig.readyForNtb());
    rig.deliver(ntb({datagram(70, 4)}));
    rig.drain();
    TEST_ASSERT_EQUAL(4, rig._frames.size());
    for (size_t i = 0; i < 4; i++)
        TEST_ASSERT_EQUAL_HEX8(i + 1, rig._frames[i][0]);
}

void test_oversized_datagram_in_the_middle()
{
    NcmRig rig;
    rig.deliver(ntb({datagram(60, 1), datagram(NetRing::FRAME_MAX + 50, 2), datagram(80, 3)}));
    rig.drain();
    TEST_ASSERT_EQUAL(2, rig._frames.size());
    TEST_ASSERT_EQUAL_HEX8(1, rig._frames[0][0]);
    TEST_ASSERT_EQUAL_HEX8(3, rig._frames[1][0]);
    TEST_ASSERT_EQUAL(1, rig._ring.swallowed());
    TEST_ASSERT_TRUE(rig.readyForNtb());
    // A too large datagram at the end of the NTB.
    rig.deliver(ntb({datagram(60, 4), datagram(NetRing::FRAME_MAX + 1, 5)}));
    rig.drain();
    TEST_ASSERT_EQUAL(3, rig._frames.size());
    TEST_ASSERT_TRUE(rig.readyForNtb());
}

void test_ring_full_in_the_middle()
{
    NcmRig rig;
    std::vector<Bytes> sent;
    for (int i = 0; i < 12; i++)
        sent.push_back(datagram(100, (uint8_t)(i + 1)));
    rig.deliver(ntb(sent));
    // Without reading only 8 fit into the ring, the rest stays in the class.
    TEST_ASSERT_TRUE(rig._ring.stalls() >= 1);
    TEST_ASSERT_FALSE_MESSAGE(rig.readyForNtb(), "the class holds the rest of the NTB");
    rig.drain();
    TEST_ASSERT_EQUAL(12, rig._frames.size());
    for (size_t i = 0; i < 12; i++)
        EXPECT_TEXT(text(sent[i]), text(rig._frames[i]));
    TEST_ASSERT_TRUE(rig.readyForNtb());
    rig.deliver(ntb({datagram(50, 99)}));
    rig.drain();
    TEST_ASSERT_EQUAL(13, rig._frames.size());
}

void test_before_the_fix_the_reception_stalls()
{
    // The old state (no tud_network_recv_renew in the callback): after the first datagram reception stalls.
    NcmRig rig(false);
    rig.deliver(ntb({datagram(60, 1), datagram(61, 2), datagram(62, 3)}));
    rig.drain();
    TEST_ASSERT_EQUAL(1, rig._frames.size());
    TEST_ASSERT_FALSE(rig.readyForNtb());
}

void test_empty_ntb_blocks_the_library()
{
    // PR 4304 of hathach/tinyusb: an NTB without datagram passes the check of the class but is never released - the
    // reception stalls until restart. Describes the state of library 3.7.4; a safeguard in the project is not possible
    // (the state is static). If the library is fixed, this test must be inverted.
    NcmRig rig;
    rig.deliver(ntb({}, 2)); // as short as the class still allows
    rig.drain();
    TEST_ASSERT_EQUAL(0, rig._frames.size());
    TEST_ASSERT_FALSE(rig.readyForNtb());
}

} // namespace

void runNcmTests()
{
    RUN_TEST(test_ntbs_with_several_datagrams);
    RUN_TEST(test_frames_arrive_without_main_loop);
    RUN_TEST(test_oversized_datagram_in_the_middle);
    RUN_TEST(test_ring_full_in_the_middle);
    RUN_TEST(test_before_the_fix_the_reception_stalls);
    RUN_TEST(test_empty_ntb_blocks_the_library);
}

#else

void runNcmTests() {}

#endif
