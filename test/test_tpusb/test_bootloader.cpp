// The command from the computer that starts the bootloader (PID_TPUSB_BOOTLOADER). The restart itself is done by main.cpp.
#include "Rig.h"
#include "tests.h"

namespace
{

const char *const WRITE_KEY = "F6 00 00 01 FA 10 01 74 70 75 73 62 42 54 4C";

void test_key_starts_bootloader()
{
    for (const char *mode : {"00", "01", "FF"}) // in every operating mode
    {
        RamFlash flash;
        Rig rig(flash, {false});
        rig.connect();
        rig.ask((std::string("F6 00 08 01 34 10 01 ") + mode).c_str());
        rig.run(300);

        EXPECT_TEXT("FB 00 00 01 FA 10 01 74 70 75 73 62 00 00 00", rig.ask("FC 00 00 01 FA 10 01"));
        TEST_ASSERT_FALSE(rig._server.bootloaderDue());

        // First the reply, then the restart.
        rig._reading = false;
        rig._messages.clear();
        rig.sendCemi(hex(WRITE_KEY));
        rig.run(500);
        TEST_ASSERT_FALSE(rig._server.bootloaderDue());
        rig._reading = true;
        rig.run(50);
        TEST_ASSERT_EQUAL(1, rig._messages.size());
        EXPECT_TEXT("F5 00 00 01 FA 10 01", text(rig._messages[0]._body));
        TEST_ASSERT_FALSE(rig._server.bootloaderDue());
        rig.run(100);
        TEST_ASSERT_TRUE(rig._server.bootloaderDue());
        TEST_ASSERT_EQUAL(0, rig.sentOnBus().size());
    }
}

void test_host_not_reading()
{
    RamFlash flash;
    Rig rig(flash, {false});
    rig.connect();
    rig._reading = false;
    rig.sendCemi(hex(WRITE_KEY));
    rig.run(1500);
    TEST_ASSERT_TRUE(rig._server.bootloaderDue());
}

void test_wrong_key_rejected()
{
    RamFlash flash;
    Rig rig(flash, {false});
    rig.connect();

    const char *const pairs[][2] = {
        {"F6 00 00 01 FA 10 01 74 70 75 73 62 42 54 4D", "F5 00 00 01 FA 00 01 01"},
        {"F6 00 00 01 FA 10 01 74 70 75 73 62 00 00 00", "F5 00 00 01 FA 00 01 01"}, // the own reply on reading
        {"F6 00 00 01 FA 10 01 00 00 00 00 00 00 00 00", "F5 00 00 01 FA 00 01 01"},
        {"F6 00 00 01 FA 10 01 74 70 75 73 62 42 54", "F5 00 00 01 FA 00 01 08"}, // length
        {"F6 00 00 01 FA 10 01 74 70 75 73 62 42 54 4C 00", "F5 00 00 01 FA 00 01 08"},
        {"F6 00 00 01 FA 10 01", "F5 00 00 01 FA 00 01 08"},
        {"F6 00 00 01 FA 20 01 74 70 75 73 62 42 54 4C", "F5 00 00 01 FA 00 01 09"}, // count, start index
        {"F6 00 00 01 FA 10 02 74 70 75 73 62 42 54 4C", "F5 00 00 01 FA 00 02 09"},
        {"F6 00 00 01 FA 10 00 74 70 75 73 62 42 54 4C", "F5 00 00 01 FA 00 00 05"},
        {"F6 00 08 01 FA 10 01 74 70 75 73 62 42 54 4C", "F5 00 08 01 FA 00 01 07"}, // other object, other instance
        {"F6 00 00 02 FA 10 01 74 70 75 73 62 42 54 4C", "F5 00 00 02 FA 00 01 07"},
        {"FC 00 00 01 FA 10 00", "FB 00 00 01 FA 10 00 00 01"},
    };
    for (auto &pair : pairs)
        EXPECT_TEXT(pair[1], rig.ask(pair[0]));
    rig.run(2000);
    TEST_ASSERT_FALSE(rig._server.bootloaderDue());
    TEST_ASSERT_TRUE(rig._server.busStatus()); // keeps running
}

// Over the bus the property does not exist, not even with the right key and in programming mode - and just as
// little through an L_Data.req to the own address.
void test_no_effect_from_bus()
{
    RamFlash flash;
    Rig rig(flash, {false});
    rig.connect();
    rig._line.setTestAcknowledge(0xCC);
    rig._device.setProgrammingMode(true);

    const struct
    {
        const char *_request;
        const char *_answer;
    } cases[] = {
        {"03 D5 00 FA 10 01", "03 D6 00 FA 00 01"},
        {"03 D7 00 FA 10 01 74 70 75 73 62 42 54 4C", "03 D6 00 FA 00 01"},
    };
    for (auto &item : cases)
    {
        rig.clear();
        rig.inject(telegram(OTHER, OWN, false, hex(item._request), 0xB0));
        rig.run(200);
        EXPECT_TEXT(text(telegram(OWN, OTHER, false, hex(item._answer), 0xB0)), rig.sentOnBus().at(0));

        rig.clear();
        rig.sendCemi(cemi(L_DATA_REQ, 0, OWN, false, hex(item._request), 0xB0));
        rig.run(50);
        EXPECT_TEXT(text(cemi(L_DATA_IND, OWN, OWN, false, hex(item._answer), 0xB0)), rig.received(L_DATA_IND).at(0));
    }

    // the cEMI command itself as payload
    rig.inject(telegram(OTHER, 0, true, Bytes{0x00} + hex(WRITE_KEY)));
    rig.inject(telegram(OTHER, OWN, false, Bytes{0x00} + hex(WRITE_KEY)));
    rig.run(2000);
    TEST_ASSERT_FALSE(rig._server.bootloaderDue());
}

} // namespace

void runBootloaderTests()
{
    RUN_TEST(test_key_starts_bootloader);
    RUN_TEST(test_host_not_reading);
    RUN_TEST(test_wrong_key_rejected);
    RUN_TEST(test_no_effect_from_bus);
}
