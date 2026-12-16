// L_Data and bus monitor through the TPUART library and the chip emulator.
#include "Rig.h"
#include "tests.h"

namespace
{

constexpr uint8_t ACK = 0xCC;
const Bytes SWITCH_ON = hex("00 81");

void test_request_confirmed()
{
    RamFlash flash;
    Rig rig(flash, {false});
    rig.connect();
    rig._line.setTestAcknowledge(ACK);

    // Source 0 and a foreign source: always the own address (03_06_03 p. 78)
    for (uint16_t source : {0x0000, 0x1234})
    {
        rig.clear();
        rig.sendCemi(cemi(L_DATA_REQ, source, GROUP, true, SWITCH_ON));
        rig.run(100);
        TEST_ASSERT_EQUAL(1, rig._messages.size());
        EXPECT_TEXT(text(cemi(L_DATA_CON, OWN, GROUP, true, SWITCH_ON)), text(rig._messages[0]._body));
        TEST_ASSERT_EQUAL(1, rig.sentOnBus().size());
        EXPECT_TEXT(text(telegram(OWN, GROUP, true, SWITCH_ON)), rig.sentOnBus()[0]);
    }

    // Additional info is skipped
    rig.clear();
    Bytes request = cemi(L_DATA_REQ, 0, GROUP, true, SWITCH_ON);
    request[1] = 4;
    request.insert(request.begin() + 2, {0x04, 0x02, 0x11, 0x22});
    rig.sendCemi(request);
    rig.run(100);
    EXPECT_TEXT(text(cemi(L_DATA_CON, OWN, GROUP, true, SWITCH_ON)), text(rig._messages.at(0)._body));
}

void test_request_not_acknowledged()
{
    RamFlash flash;
    Rig rig(flash, {false});
    rig.connect();

    rig.sendCemi(cemi(L_DATA_REQ, 0, GROUP, true, SWITCH_ON));
    rig.run(500);
    TEST_ASSERT_EQUAL(1, rig._messages.size());
    EXPECT_TEXT(text(cemi(L_DATA_CON, OWN, GROUP, true, SWITCH_ON, 0xBD)), text(rig._messages[0]._body));
    TEST_ASSERT_EQUAL(4, rig.sentOnBus().size()); // three repetitions
}

void test_frame_formats()
{
    RamFlash flash;
    Rig rig(flash, {false});
    rig.connect();
    rig._line.setTestAcknowledge(ACK);

    for (size_t size : {0, 1, 14, 15, 16, 54, 55, 200, 254})
    {
        rig.clear();
        Bytes tpdu = fill(size + 1, 0x00);
        for (size_t i = 2; i < tpdu.size(); i++)
            tpdu[i] = (uint8_t)i;
        rig.sendCemi(cemi(L_DATA_REQ, 0, GROUP, true, tpdu));
        rig.run(700);
        TEST_ASSERT_EQUAL(1, rig._messages.size());
        EXPECT_TEXT(text(cemi(L_DATA_CON, OWN, GROUP, true, tpdu)), text(rig._messages[0]._body));
        TEST_ASSERT_EQUAL(1, rig.sentOnBus().size());
        EXPECT_TEXT(text(telegram(OWN, GROUP, true, tpdu)), rig.sentOnBus()[0]);
    }

    // Short but extended requested: stays extended. Long but standard requested: becomes extended.
    rig.clear();
    rig.sendCemi(cemi(L_DATA_REQ, 0, GROUP, true, SWITCH_ON, 0x3C));
    rig.run(100);
    EXPECT_TEXT(text(cemi(L_DATA_CON, OWN, GROUP, true, SWITCH_ON, 0x3C)), text(rig._messages.at(0)._body));

    rig.clear();
    Bytes wrongType = cemi(L_DATA_REQ, 0, GROUP, true, fill(21, 0));
    wrongType[2] |= 0x80;
    rig.sendCemi(wrongType);
    rig.run(100);
    EXPECT_TEXT(text(cemi(L_DATA_CON, OWN, GROUP, true, fill(21, 0))), text(rig._messages.at(0)._body));
}

void test_unusable_requests()
{
    RamFlash flash;
    Rig rig(flash, {false});
    rig.connect();

    Bytes request = cemi(L_DATA_REQ, 0, GROUP, true, SWITCH_ON);
    for (size_t length = 1; length < request.size(); length++)
        rig.sendCemi(Bytes(request.begin(), request.begin() + length));
    rig.sendCemi(request + hex("00"));
    request[1] = 0xFF;
    rig.sendCemi(request);
    rig.run(100);
    TEST_ASSERT_EQUAL(0, rig._messages.size());
    TEST_ASSERT_EQUAL(0, rig.sentOnBus().size());

    // Length 255 is the escape code: do not send, confirm negatively (03_02_02 p. 38)
    rig.sendCemi(cemi(L_DATA_REQ, 0, GROUP, true, fill(256, 0)));
    rig.run(100);
    TEST_ASSERT_EQUAL(0, rig.sentOnBus().size());
    TEST_ASSERT_EQUAL(1, rig._messages.size());
    EXPECT_TEXT(text(cemi(L_DATA_CON, OWN, GROUP, true, fill(256, 0), 0x3D)), text(rig._messages[0]._body));

    // without own address
    rig._device.setAddress(0);
    rig.clear();
    rig.sendCemi(cemi(L_DATA_REQ, 0, GROUP, true, SWITCH_ON));
    rig.run(100);
    TEST_ASSERT_EQUAL(0, rig.sentOnBus().size());
    EXPECT_TEXT(text(cemi(L_DATA_CON, 0, GROUP, true, SWITCH_ON, 0xBD)), text(rig._messages.at(0)._body));
}

void test_indications()
{
    RamFlash flash;
    Rig rig(flash, {false});
    rig.connect();

    rig.inject(telegram(OTHER, GROUP, true, SWITCH_ON));
    rig.inject(telegram(OTHER, 0x0000, true, hex("01 00")));
    rig.inject(telegram(OTHER, 0x1007, false, hex("03 00")));    // foreign address: do not report
    rig.inject(telegram(OTHER, OWN, false, hex("43 D6 00 0B"))); // own
    rig.inject(telegram(OTHER, GROUP, true, fill(255, 0x00)));

    std::vector<std::string> inds = rig.received(L_DATA_IND);
    TEST_ASSERT_EQUAL(4, inds.size());
    EXPECT_TEXT(text(cemi(L_DATA_IND, OTHER, GROUP, true, SWITCH_ON)), inds[0]);
    EXPECT_TEXT(text(cemi(L_DATA_IND, OTHER, 0, true, hex("01 00"))), inds[1]);
    EXPECT_TEXT(text(cemi(L_DATA_IND, OTHER, OWN, false, hex("43 D6 00 0B"))), inds[2]);
    EXPECT_TEXT(text(cemi(L_DATA_IND, OTHER, GROUP, true, fill(255, 0x00))), inds[3]);
    TEST_ASSERT_EQUAL(0, rig.sentOnBus().size());

    // Repetition of an already received telegram: do not report (03_06_03 p. 81)
    rig.clear();
    rig.inject(telegram(OTHER, GROUP, true, hex("00 80")));
    rig.inject(telegram(OTHER, GROUP, true, hex("00 80"), 0x9C));
    TEST_ASSERT_EQUAL(1, rig.received(L_DATA_IND).size());

    // Operating mode "no layer": report nothing, sending works (03_06_03 p. 115)
    rig._line.setTestAcknowledge(ACK);
    rig.sendCemi(hex("F6 00 08 01 34 10 01 FF"));
    rig.run(20);
    rig.clear();
    rig.inject(telegram(OTHER, GROUP, true, SWITCH_ON));
    TEST_ASSERT_EQUAL(0, rig._messages.size());
    rig.sendCemi(cemi(L_DATA_REQ, 0, GROUP, true, SWITCH_ON));
    rig.run(100);
    TEST_ASSERT_EQUAL(1, rig.received(L_DATA_CON).size());
}

void test_acknowledges()
{
    for (bool ackGroups : {false, true})
    {
        RamFlash flash;
        Rig rig(flash, {ackGroups});
        rig.connect();

        rig.inject(telegram(OTHER, OWN, false, hex("43 D6 00 0B")));
        TEST_ASSERT_EQUAL_HEX8(ACK, rig.lastAcknowledge());
        rig.inject(telegram(OTHER, 0x1007, false, hex("03 00")));
        TEST_ASSERT_EQUAL_HEX8(0xFF, rig.lastAcknowledge());
        rig.inject(telegram(OTHER, GROUP, true, SWITCH_ON));
        TEST_ASSERT_EQUAL_HEX8(ackGroups ? ACK : 0xFF, rig.lastAcknowledge());
        rig.inject(telegram(OTHER, 0, true, hex("01 00")));
        TEST_ASSERT_EQUAL_HEX8(ACK, rig.lastAcknowledge());

        // A new address applies immediately (03_05_01 §4.7.6.3.1)
        rig.ask("F6 00 00 01 3A 10 01 07");
        rig.inject(telegram(OTHER, 0x1007, false, hex("03 D6 00 0B")));
        TEST_ASSERT_EQUAL_HEX8(ACK, rig.lastAcknowledge());
        TEST_ASSERT_EQUAL_HEX16(ackGroups ? 0x1007 : 0, rig._chip.ownAddress());
    }
}

void test_many_requests()
{
    RamFlash flash;
    Rig rig(flash, {false});
    rig.connect();
    rig._line.setTestAcknowledge(ACK);

    for (uint8_t i = 0; i < 12; i++)
        rig.sendCemi(cemi(L_DATA_REQ, 0, GROUP, true, {0x00, 0x80, i}));
    rig.run(2000);
    std::vector<std::string> cons = rig.received(L_DATA_CON);
    TEST_ASSERT_EQUAL(12, cons.size());
    for (uint8_t i = 0; i < 12; i++)
        EXPECT_TEXT(text(cemi(L_DATA_CON, OWN, GROUP, true, {0x00, 0x80, i})), cons[i]);

    // more than the queue holds: every order gets a result
    rig.clear();
    for (uint8_t i = 0; i < 20; i++)
        rig.sendCemi(cemi(L_DATA_REQ, 0, GROUP, true, {0x00, 0x80, i}));
    rig.run(2000);
    TEST_ASSERT_EQUAL(20, rig.received(L_DATA_CON).size());
}

void test_bus_loss()
{
    RamFlash flash;
    Rig rig(flash, {false});
    rig.connect();
    rig._line.setTestAcknowledge(ACK);

    rig._line.setBusVoltage(false);
    rig.sendCemi(cemi(L_DATA_REQ, 0, GROUP, true, SWITCH_ON));
    rig.run(8000);
    TEST_ASSERT_EQUAL(0, rig.received(L_DATA_CON).size()); // medium fault: no confirmation (03_06_03 p. 75)
    TEST_ASSERT_EQUAL(1, rig._messages.size());
    EXPECT_TEXT("03 00", text(rig._messages[0]._body));
    EXPECT_TEXT("FB 00 08 01 35 10 01 00 00", rig.ask("FC 00 08 01 35 10 01"));

    rig.clear();
    rig._line.setBusVoltage(true);
    rig.run(8000);
    TEST_ASSERT_EQUAL(1, rig._messages.size());
    EXPECT_TEXT("03 01", text(rig._messages[0]._body));
    TEST_ASSERT_EQUAL(0, rig.sentOnBus().size()); // nothing is resent

    rig.sendCemi(cemi(L_DATA_REQ, 0, GROUP, true, SWITCH_ON));
    rig.run(100);
    TEST_ASSERT_EQUAL(1, rig.received(L_DATA_CON).size());
}

void test_bus_monitor()
{
    RamFlash flash;
    Rig rig(flash, {false});
    rig.connect();
    EXPECT_TEXT("F5 00 08 01 34 10 01", rig.ask("F6 00 08 01 34 10 01 01"));
    rig.run(200);
    TEST_ASSERT_TRUE(rig._chip.busMonitor());
    EXPECT_TEXT("FB 00 08 01 34 10 01 01", rig.ask("FC 00 08 01 34 10 01"));
    rig.clear();

    const Bytes telegrams[] = {telegram(OTHER, GROUP, true, SWITCH_ON), telegram(OTHER, 0x1007, false, hex("03 00")),
                               telegram(OTHER, GROUP, true, fill(255, 0x00))};
    uint8_t sequence = 0;
    for (const Bytes &tp : telegrams)
    {
        rig._messages.clear();
        rig.inject(tp);
        TEST_ASSERT_EQUAL(1, rig._messages.size());
        Bytes body = rig._messages[0]._body;
        EXPECT_TEXT("2B 07 03 01", text(Bytes(body.begin(), body.begin() + 4)));
        TEST_ASSERT_EQUAL_HEX8(sequence++, body[4]);
        EXPECT_TEXT("04 02", text(Bytes(body.begin() + 5, body.begin() + 7)));
        EXPECT_TEXT(text(tp), text(Bytes(body.begin() + 9, body.end())));
    }

    // In bus monitor nothing is sent and nothing acknowledged (03_06_03 Table 13 p. 98)
    rig.clear();
    rig.sendCemi(cemi(L_DATA_REQ, 0, GROUP, true, SWITCH_ON));
    rig.sendCemi(cemi(L_DATA_REQ, 0, OWN, false, hex("80")));
    rig.run(4000);
    TEST_ASSERT_EQUAL(0, rig._messages.size());
    TEST_ASSERT_EQUAL(0, rig.sentOnBus().size());

    rig.ask("F6 00 08 01 34 10 01 00");
    rig.run(1500);
    TEST_ASSERT_FALSE(rig._chip.busMonitor());
    rig.clear();
    rig.inject(telegram(OTHER, GROUP, true, SWITCH_ON));
    TEST_ASSERT_EQUAL(1, rig.received(L_DATA_IND).size());
    TEST_ASSERT_EQUAL(0, rig.received(L_BUSMON_IND).size());
}

// Acknowledgements come as a separate message. For this the line needs a second device that acknowledges.
void test_bus_monitor_acknowledge()
{
    RamFlash flash;
    Rig rig(flash, {false});
    rig.connect();

    TPUart::Emulator::Ncn5120 chip(TPUart::Emulator::Ncn5120::Variant::Ncn5120);
    TPUart::Interface::Emulator interface(chip);
    TPUart::DataLinkLayer other(interface);
    TPUart::AckType answer = TPUart::AckType::Addressed;
    other.registerCheckAcknowledge([&](uint16_t, bool) { return answer; });
    rig._line.attach(chip);
    other.begin(TPUart::BcuType::Ncn5120);
    rig._other = &other;
    rig.run(500);
    TEST_ASSERT_TRUE(other.isConnected());

    rig.sendCemi(hex("F6 00 08 01 34 10 01 01"));
    rig.run(200);
    const struct
    {
        TPUart::AckType _answer;
        const char *_expected;
    } cases[] = {{TPUart::AckType::Addressed, "CC"}, {TPUart::AckType::Nack, "0C"}, {TPUart::AckType::Busy, "C0"}};
    uint8_t value = 0;
    for (auto &item : cases)
    {
        rig.clear();
        answer = item._answer;
        Bytes tp = telegram(OTHER, GROUP, true, {0x00, (uint8_t)(0x80 | value++)});
        TEST_ASSERT_TRUE(rig._line.injectTelegram(tp.data(), (uint16_t)tp.size()));
        rig.run(60);
        TEST_ASSERT_EQUAL(2, rig._messages.size());
        Bytes acknowledge = rig._messages[1]._body;
        EXPECT_TEXT(item._expected, text(Bytes(acknowledge.begin() + 9, acknowledge.end())));
        TEST_ASSERT_EQUAL_HEX8((rig._messages[0]._body[4] + 1) & 7, acknowledge[4]);
    }
    rig._other = nullptr;
    other.end();
    rig._line.detach(chip);
}

void test_output_full()
{
    RamFlash flash;
    Rig rig(flash, {false});
    rig.connect();
    rig.ask("F6 00 08 01 34 10 01 01");
    rig.run(200);
    rig.clear();

    // The computer does not read: bus traffic fills only up to the reserve, replies still fit in.
    // Long telegrams (five reports), so that the output is full before the read deadline expires.
    rig._reading = false;
    Bytes longTelegram = telegram(OTHER, GROUP, true, fill(255, 0x00));
    for (size_t i = 0; i < 20; i++)
    {
        rig._line.injectTelegram(longTelegram.data(), (uint16_t)longTelegram.size());
        for (int j = 0; j < 280; j++) // ticking faster than the clock, the emulator delivers one octet per tick
            rig._server.link().tick();
        rig.run(10);
    }
    TEST_ASSERT_TRUE(rig._server.dropped() > 0);
    rig.sendCemi(hex("FC 00 08 01 34 10 01"));
    rig._reading = true;
    rig.run(100);
    TEST_ASSERT_EQUAL((UsbServer::REPORTS - UsbServer::RESERVE) / 5, rig.received(L_BUSMON_IND).size());
    TEST_ASSERT_EQUAL(1, rig.received(M_PROP_READ_CON).size());

    // The next telegram carries the lost bit, the one after it no longer.
    rig.clear();
    Bytes tp = telegram(OTHER, GROUP, true, SWITCH_ON);
    rig.inject(tp);
    rig.inject(tp);
    TEST_ASSERT_BITS_HIGH(0x08, rig._messages.at(0)._body[4]);
    TEST_ASSERT_BITS_LOW(0x08, rig._messages.at(1)._body[4]);

    // After one second without a consumer everything waiting is stale.
    rig._reading = false;
    rig.inject(tp);
    TEST_ASSERT_NOT_NULL(rig._server.nextReport());
    rig.run(1100);
    TEST_ASSERT_NULL(rig._server.nextReport());

    // This gap also shows the lost bit.
    rig._reading = true;
    rig._messages.clear();
    rig.inject(tp);
    rig.inject(tp);
    TEST_ASSERT_BITS_HIGH(0x08, rig._messages.at(0)._body[4]);
    TEST_ASSERT_BITS_LOW(0x08, rig._messages.at(1)._body[4]);
}

void test_host_gone()
{
    RamFlash flash;
    Rig rig(flash, {false});
    rig.connect();
    rig._line.setTestAcknowledge(ACK);

    for (uint8_t i = 0; i < 5; i++)
        rig.sendCemi(cemi(L_DATA_REQ, 0, GROUP, true, {0x00, 0x80, i}));
    rig.run(1);
    rig._server.hostPresent(false);
    rig.run(5000);
    TEST_ASSERT_TRUE(rig.sentOnBus().size() <= 1); // what the chip already had
    rig.inject(telegram(OTHER, GROUP, true, SWITCH_ON));
    TEST_ASSERT_EQUAL(0, rig._messages.size());

    // Torn-off message, then reconnected
    uint8_t body[100] = {}, report[REPORT_SIZE];
    buildReport(report, 0, PROTOCOL_KNX, EMI_CEMI, body, sizeof(body));
    rig._server.receiveReport(report, micros());
    rig._server.hostPresent(true);
    buildReport(report, 1, PROTOCOL_KNX, EMI_CEMI, body, sizeof(body));
    rig._server.receiveReport(report, micros());
    EXPECT_TEXT("FB 00 08 01 34 10 01 00", rig.ask("FC 00 08 01 34 10 01"));
}

} // namespace

void runLinkTests()
{
    RUN_TEST(test_request_confirmed);
    RUN_TEST(test_request_not_acknowledged);
    RUN_TEST(test_frame_formats);
    RUN_TEST(test_unusable_requests);
    RUN_TEST(test_indications);
    RUN_TEST(test_acknowledges);
    RUN_TEST(test_many_requests);
    RUN_TEST(test_bus_loss);
    RUN_TEST(test_bus_monitor);
    RUN_TEST(test_bus_monitor_acknowledge);
    RUN_TEST(test_output_full);
    RUN_TEST(test_host_gone);
}
