// Mode switch: button sequences (ButtonGesture), property PID_TPUSB_MODE over HID and KNXnet/IP, storage of the mode.
#include "TPUsb/ButtonGesture.h"
#include "Rig.h"
#include "tests.h"

namespace
{

using Event = ButtonGesture::Event;

// Hold the button from 'press' to 'release' ms; returns the event on release.
Event hold(uint32_t ms, uint32_t start = 1000)
{
    ButtonGesture gesture;
    gesture.update(false, start - 500);
    Event event = gesture.update(true, start);
    TEST_ASSERT_TRUE(event == Event::None);
    for (uint32_t t = start + 10; t <= start + ms - 10; t += 10)
    {
        Event e = gesture.update(true, t);
        if (e != Event::None) return e;
    }
    return gesture.update(false, start + ms);
}

void test_button_windows()
{
    TEST_ASSERT_TRUE(hold(100) == Event::ProgrammingToggle);
    TEST_ASSERT_TRUE(hold(1900) == Event::ProgrammingToggle);
    TEST_ASSERT_TRUE(hold(2000) == Event::None);
    TEST_ASSERT_TRUE(hold(3900) == Event::None);
    TEST_ASSERT_TRUE(hold(4000) == Event::SwitchMode);
    TEST_ASSERT_TRUE(hold(9900) == Event::SwitchMode);
    TEST_ASSERT_TRUE(hold(10000) == Event::None);
    TEST_ASSERT_TRUE(hold(14000) == Event::None);
    TEST_ASSERT_TRUE(hold(15010) == Event::Bootloader);
    TEST_ASSERT_TRUE(hold(20000) == Event::Bootloader);
}

void test_button_bounce_is_ignored()
{
    ButtonGesture gesture;
    gesture.update(false, 0);
    TEST_ASSERT_TRUE(gesture.update(true, 100) == Event::None);
    // Bouncing under 30 ms: nothing.
    TEST_ASSERT_TRUE(gesture.update(false, 110) == Event::None);
    TEST_ASSERT_TRUE(gesture.update(true, 115) == Event::None);
    TEST_ASSERT_TRUE(gesture.update(false, 400) == Event::ProgrammingToggle);
}

void test_button_release_window()
{
    ButtonGesture gesture;
    gesture.update(false, 0);
    gesture.update(true, 100);
    TEST_ASSERT_FALSE(gesture.releaseNow(3000));
    TEST_ASSERT_TRUE(gesture.releaseNow(4100));
    TEST_ASSERT_TRUE(gesture.releaseNow(9000));
    TEST_ASSERT_FALSE(gesture.releaseNow(10100));
    gesture.update(false, 5000);
    TEST_ASSERT_FALSE(gesture.releaseNow(5100));
}

const char *const READ_MODE = "FC 00 00 01 FB 10 01";
const char *const WRITE_NETWORK = "F6 00 00 01 FB 10 01 74 70 75 73 62 4D 44 01";
const char *const WRITE_HID = "F6 00 00 01 FB 10 01 74 70 75 73 62 4D 44 00";

void test_mode_property_over_hid()
{
    RamFlash flash;
    Rig rig(flash, {false});
    rig.connect();

    EXPECT_TEXT("FB 00 00 01 FB 10 01 74 70 75 73 62 4D 44 00", rig.ask(READ_MODE));
    TEST_ASSERT_FALSE(rig._server.modeSwitchDue());

    // The same mode once more: confirmed, no restart.
    EXPECT_TEXT("F5 00 00 01 FB 10 01", rig.ask(WRITE_HID));
    rig.run(1000);
    TEST_ASSERT_FALSE(rig._server.modeSwitchDue());

    // Wrong key and wrong mode: 01h (value out of range); too short: 08h (type conflict); wrong count: 09h. Nothing happens.
    EXPECT_TEXT("F5 00 00 01 FB 00 01 01", rig.ask("F6 00 00 01 FB 10 01 74 70 75 73 62 4D 45 01"));
    EXPECT_TEXT("F5 00 00 01 FB 00 01 01", rig.ask("F6 00 00 01 FB 10 01 74 70 75 73 62 4D 44 02"));
    EXPECT_TEXT("F5 00 00 01 FB 00 01 01", rig.ask("F6 00 00 01 FB 10 01 74 70 75 73 62 42 54 4C")); // the key of the bootloader
    EXPECT_TEXT("F5 00 00 01 FB 00 01 08", rig.ask("F6 00 00 01 FB 10 01 74 70 75 73 62 4D 44"));
    EXPECT_TEXT("F5 00 00 01 FB 00 01 09", rig.ask("F6 00 00 01 FB 20 01 74 70 75 73 62 4D 44 01"));
    rig.run(1000);
    TEST_ASSERT_FALSE(rig._server.modeSwitchDue());
    TEST_ASSERT_TRUE(rig._device.mode() == UsbMode::Hid);

    // The right key: first the reply, then the restart; the mode is already stored.
    rig._reading = false;
    rig._messages.clear();
    rig.sendCemi(hex(WRITE_NETWORK));
    rig.run(500);
    TEST_ASSERT_FALSE(rig._server.modeSwitchDue());
    rig._reading = true;
    rig.run(50);
    TEST_ASSERT_EQUAL(1, rig._messages.size());
    EXPECT_TEXT("F5 00 00 01 FB 10 01", text(rig._messages[0]._body));
    rig.run(100);
    TEST_ASSERT_TRUE(rig._server.modeSwitchDue());
    TEST_ASSERT_TRUE(rig._server.requestedMode() == UsbMode::Network);
    TEST_ASSERT_FALSE(rig._server.bootloaderDue());
    TEST_ASSERT_EQUAL(0, rig.sentOnBus().size());
}

void test_mode_property_not_over_bus()
{
    RamFlash flash;
    Rig rig(flash, {false});
    rig.connect();
    // As a telegram from the bus (A_PropertyValue_Write to the address of the device) the command has no effect; as with the bootloader.
    rig._device.setProgrammingMode(true);
    rig.inject(telegram(OTHER, OWN, false, hex("43 D7 00 FB 10 01 74 70 75 73 62 4D 44 01"), 0xBC));
    rig.run(1000);
    TEST_ASSERT_FALSE(rig._server.modeSwitchDue());
    TEST_ASSERT_TRUE(rig._device.mode() == UsbMode::Hid);
}

void test_mode_property_over_ip()
{
    RamFlash flash;
    // From the properties of the IP test rig: see test_knxip.cpp (test_bootloader_property_in_network_mode); here only the mode.
    Rig rig(flash, {false});
    rig.connect();
    rig.ask(WRITE_NETWORK);
    rig.run(500);
    TEST_ASSERT_TRUE(rig._server.modeSwitchDue());
    // Stored at rest or by the owner (flush).
    rig._device.setMode(rig._server.requestedMode());
    rig._device.store().flush();
    TEST_ASSERT_TRUE(flash._programmed > 0);
}

void test_mode_stored_and_restored()
{
    RamFlash flash;
    {
        Rig rig(flash, {false});
        TEST_ASSERT_TRUE(rig._device.mode() == UsbMode::Hid); // default
        rig._device.setMode(UsbMode::Network);
        rig._device.store().flush();
    }
    {
        Rig rig(flash, {false});
        TEST_ASSERT_TRUE(rig._device.mode() == UsbMode::Network);
        TEST_ASSERT_EQUAL_HEX16(OWN, rig._device.address());
    }

    // The mode does not change the address and vice versa.
    {
        Rig rig(flash, {false});
        rig._device.setAddress(0x1234);
        rig._device.store().flush();
    }
    {
        Rig rig(flash, {false});
        TEST_ASSERT_TRUE(rig._device.mode() == UsbMode::Network);
        TEST_ASSERT_EQUAL_HEX16(0x1234, rig._device.address());
    }
}

void test_mode_written_only_on_change()
{
    RamFlash flash;
    Rig rig(flash, {false});
    rig.connect();
    rig.run(20000);
    int before = flash._programmed;
    rig._device.setMode(UsbMode::Hid); // already so
    rig._device.store().flush();
    rig.run(20000);
    TEST_ASSERT_EQUAL(before, flash._programmed);
}

} // namespace

void runModeTests()
{
    RUN_TEST(test_button_windows);
    RUN_TEST(test_button_bounce_is_ignored);
    RUN_TEST(test_button_release_window);
    RUN_TEST(test_mode_property_over_hid);
    RUN_TEST(test_mode_property_not_over_bus);
    RUN_TEST(test_mode_property_over_ip);
    RUN_TEST(test_mode_stored_and_restored);
    RUN_TEST(test_mode_written_only_on_change);
}
