// Assigning the physical address: over USB (property), over the bus and over the own interface.
#include "Rig.h"
#include "tests.h"

namespace
{

constexpr uint8_t ACK = 0xCC;
constexpr uint16_t NEW_ADDRESS = 0x10F0;

// ---- Storage ----

uint16_t stored(RamFlash &flash)
{
    return AddressStore(flash, &flash._legacy).load(OWN);
}

void test_store()
{
    RamFlash flash;
    AddressStore store(flash, &flash._legacy);
    TEST_ASSERT_EQUAL_HEX16(OWN, store.load(OWN));
    TEST_ASSERT_TRUE(store.loadResult() == LoadResult::Defaults);
    TEST_ASSERT_TRUE(store.mode() == UsbMode::Hid);

    store.save(0x1101);
    store.save(0x1102); // two changes in quick succession: one write
    store.loop(true);
    TEST_ASSERT_EQUAL(0, flash._programmed);
    nativeClockUs() += 2100000;
    store.loop(false); // no rest
    TEST_ASSERT_EQUAL(0, flash._programmed);
    store.loop(true);
    TEST_ASSERT_EQUAL(1, flash._programmed);
    TEST_ASSERT_EQUAL_HEX16(0x1102, stored(flash));

    store.save(0x1103); // without rest after ten seconds at the latest
    nativeClockUs() += 10100000;
    store.loop(false);
    TEST_ASSERT_EQUAL(2, flash._programmed);

    store.save(0x1104); // back to the old value: nothing to do
    store.save(0x1103);
    TEST_ASSERT_FALSE(store.pending());

    // address and mode together, both survive the restart
    store.saveMode(UsbMode::Network);
    store.save(0x1210);
    store.flush();
    AddressStore again(flash, &flash._legacy);
    TEST_ASSERT_EQUAL_HEX16(0x1210, again.load(OWN));
    TEST_ASSERT_TRUE(again.loadResult() == LoadResult::File);
    TEST_ASSERT_TRUE(again.mode() == UsbMode::Network);
    again.saveMode(UsbMode::Hid);
    again.flush();
    TEST_ASSERT_TRUE(AddressStore(flash).load(OWN) == 0x1210);
    AddressStore third(flash);
    third.load(OWN);
    TEST_ASSERT_TRUE(third.mode() == UsbMode::Hid);
}

// The file has a fixed format; what does not fit counts as unreadable, and the next change replaces it.
void test_store_file_format()
{
    RamFlash flash;
    AddressStore store(flash);
    store.load(OWN);
    store.saveMode(UsbMode::Network);
    store.save(0x10F0);
    store.flush();
    TEST_ASSERT_EQUAL(8, flash._length);
    EXPECT_TEXT("74 70 73 31 10 F0 01", text(Bytes(flash._file, flash._file + 7)));
    TEST_ASSERT_EQUAL_HEX8(0x10 ^ 0xF0 ^ 0x01 ^ 0x5A, flash._file[7]);

    for (int bad = 0; bad < 4; bad++)
    {
        RamFlash broken;
        memcpy(broken._file, flash._file, 8);
        broken._length = 8;
        broken._state = SettingsFile::Read::Ok;
        if (bad == 0) broken._file[3] = 'X';  // identifier
        if (bad == 1) broken._file[7] ^= 1;   // check octet
        if (bad == 2) broken._file[6] = 2;    // mode unknown
        if (bad == 3) broken._length = 5;     // truncated
        AddressStore other(broken);
        TEST_ASSERT_EQUAL_HEX16(OWN, other.load(OWN));
        TEST_ASSERT_TRUE(other.loadResult() == LoadResult::Unreadable);
        TEST_ASSERT_TRUE(other.mode() == UsbMode::Hid);
        other.save(0x1105); // the next change replaces the file
        other.flush();
        TEST_ASSERT_EQUAL_HEX16(0x1105, AddressStore(broken).load(OWN));
    }

    RamFlash unreadable;
    unreadable._state = SettingsFile::Read::Unreadable;
    TEST_ASSERT_TRUE(AddressStore(unreadable).load(OWN) == OWN);
    RamFlash none;
    none._state = SettingsFile::Read::Unavailable;
    AddressStore lonely(none);
    TEST_ASSERT_EQUAL_HEX16(OWN, lonely.load(OWN));
    TEST_ASSERT_TRUE(lonely.loadResult() == LoadResult::Unavailable);
    none._failWrites = true;
    lonely.save(0x1106); // no file system: applies until the restart, tried once
    lonely.flush();
    TEST_ASSERT_EQUAL(1, lonely.failures());
    TEST_ASSERT_FALSE(lonely.pending());
}

// First start with file system: the address from the old sector is adopted once, the sector never read again
// as soon as the file is there. Foreign content and aborted pages there do not count.
void test_store_takes_over_legacy_sector()
{
    RamFlash flash;
    memset(flash._legacy._data, 0x5A, FlashSector::SIZE); // foreign content
    AddressStore none(flash, &flash._legacy);
    TEST_ASSERT_EQUAL_HEX16(OWN, none.load(OWN));
    TEST_ASSERT_TRUE(none.loadResult() == LoadResult::Defaults);

    memset(flash._legacy._data, 0xFF, FlashSector::SIZE);
    memcpy(flash._legacy._data, "tpu1\x11\x05\xEE\xFA", 8);
    memcpy(flash._legacy._data + FlashSector::PAGE, "tpu1\x11\x06\xFF\xFF", 8); // aborted: does not count
    AddressStore store(flash, &flash._legacy);
    TEST_ASSERT_EQUAL_HEX16(0x1105, store.load(OWN));
    TEST_ASSERT_TRUE(store.loadResult() == LoadResult::Migrated);
    TEST_ASSERT_TRUE(store.pending());
    TEST_ASSERT_EQUAL(0, flash._programmed);
    nativeClockUs() += 2100000;
    store.loop(true); // like every change: at rest
    TEST_ASSERT_EQUAL(1, flash._programmed);
    TEST_ASSERT_FALSE(store.pending());

    // After that the file applies, also against the old sector.
    store.save(0x1301);
    store.flush();
    memcpy(flash._legacy._data, "tpu1\x11\x07\xEE\xF8", 8);
    TEST_ASSERT_EQUAL_HEX16(0x1301, AddressStore(flash, &flash._legacy).load(OWN));
}

// None of it touches the bus.
void test_address_by_property()
{
    RamFlash flash;
    {
        Rig rig(flash, {false});
        rig.connect();
        EXPECT_TEXT("F5 00 00 01 39 10 01", rig.ask("F6 00 00 01 39 10 01 11"));
        EXPECT_TEXT("F5 00 00 01 3A 10 01", rig.ask("F6 00 00 01 3A 10 01 2A"));
        EXPECT_TEXT("FB 00 00 01 39 10 01 11", rig.ask("FC 00 00 01 39 10 01"));
        EXPECT_TEXT("FB 00 08 01 3A 10 01 2A", rig.ask("FC 00 08 01 3A 10 01")); // the same in the cEMI server object
        TEST_ASSERT_EQUAL(0, flash._programmed);
        rig.run(3000);
        TEST_ASSERT_EQUAL(1, flash._programmed);

        rig.ask("F6 00 08 01 3A 10 01 2A"); // unchanged: no write
        rig.run(12000);
        TEST_ASSERT_EQUAL(1, flash._programmed);
        TEST_ASSERT_EQUAL(0, rig.sentOnBus().size());
    }
    Rig rig(flash, {false}); // restart
    rig.connect();
    TEST_ASSERT_EQUAL_HEX16(0x112A, rig._device.address());
    EXPECT_TEXT("FB 00 00 01 3A 10 01 2A", rig.ask("FC 00 00 01 3A 10 01"));
}

// Nothing stored, as delivered: the device has the address of an unassigned device and is given one like any other.
// Switching the USB mode alone does not turn it into an assigned one.
void test_unassigned_as_delivered()
{
    DeviceIdentity identity = IDENTITY;
    identity._defaultAddress = UNASSIGNED_ADDRESS;
    RamFlash flash;
    {
        Rig rig(flash, {false}, identity);
        rig.connect();
        rig._line.setTestAcknowledge(ACK);
        EXPECT_TEXT("FB 00 00 01 39 10 01 FF", rig.ask("FC 00 00 01 39 10 01"));
        EXPECT_TEXT("FB 00 00 01 3A 10 01 FF", rig.ask("FC 00 00 01 3A 10 01"));
        rig._device.setMode(UsbMode::Network);
        rig._device.store().flush();
    }
    {
        Rig rig(flash, {false}, identity); // restart
        rig.connect();
        rig._line.setTestAcknowledge(ACK);
        TEST_ASSERT_EQUAL_HEX16(0xFFFF, rig._device.address());

        rig._device.setProgrammingMode(true);
        rig.inject(telegram(OTHER, 0, true, hex("01 00"), 0xB0));
        rig.run(100);
        TEST_ASSERT_EQUAL(1, rig.sentOnBus().size());
        EXPECT_TEXT(text(telegram(0xFFFF, 0, true, hex("01 40"), 0xB0)), rig.sentOnBus()[0]);
        rig.inject(telegram(OTHER, 0, true, hex("00 C0 10 F0"), 0xB0));
        rig.run(3000);
        TEST_ASSERT_EQUAL_HEX16(NEW_ADDRESS, rig._device.address());
    }
    Rig rig(flash, {false}, identity);
    TEST_ASSERT_EQUAL_HEX16(NEW_ADDRESS, rig._device.address());
}

// ---- over the bus ----

// A management client on the bus: sends from OTHER, returns what the device then sends.
std::vector<std::string> exchange(Rig &rig, uint16_t destination, bool group, const char *tpdu)
{
    rig._line.clearRecords();
    rig.inject(telegram(OTHER, destination, group, hex(tpdu), 0xB0));
    rig.run(100);
    return rig.sentOnBus();
}

std::string reply(uint16_t source, const char *tpdu)
{
    return text(telegram(source, OTHER, false, hex(tpdu), 0xB0));
}

void test_programming_over_bus()
{
    RamFlash flash;
    {
        Rig rig(flash, {false});
        rig.connect();
        rig._line.setTestAcknowledge(ACK);

        // without programming mode: silence
        TEST_ASSERT_EQUAL(0, exchange(rig, 0, true, "01 00").size());
        TEST_ASSERT_EQUAL(0, exchange(rig, 0, true, "00 C0 10 F0").size());
        TEST_ASSERT_EQUAL_HEX16(OWN, rig._device.address());

        // NM_IndividualAddress_Write (03_05_02 v02.01.02 §2.3 p. 13-15)
        rig._device.setProgrammingMode(true);
        TEST_ASSERT_EQUAL(0, exchange(rig, NEW_ADDRESS, false, "80").size()); // 1. address free?
        TEST_ASSERT_EQUAL_HEX8(0xFF, rig.lastAcknowledge());

        std::vector<std::string> sent = exchange(rig, 0, true, "01 00"); // 2. who is in programming mode?
        TEST_ASSERT_EQUAL(1, sent.size());
        EXPECT_TEXT(text(telegram(OWN, 0, true, hex("01 40"), 0xB0)), sent[0]);

        TEST_ASSERT_EQUAL(0, exchange(rig, 0, true, "00 C0 10 F0").size()); // 3. write
        TEST_ASSERT_EQUAL_HEX16(NEW_ADDRESS, rig._device.address());

        TEST_ASSERT_EQUAL(0, exchange(rig, NEW_ADDRESS, false, "80").size()); // 4. check and restart
        TEST_ASSERT_EQUAL_HEX8(ACK, rig.lastAcknowledge());
        sent = exchange(rig, NEW_ADDRESS, false, "43 00");
        TEST_ASSERT_EQUAL(2, sent.size());
        EXPECT_TEXT(reply(NEW_ADDRESS, "C2"), sent[0]);
        EXPECT_TEXT(reply(NEW_ADDRESS, "43 40 03 10"), sent[1]);
        TEST_ASSERT_EQUAL(0, exchange(rig, NEW_ADDRESS, false, "C2").size());
        sent = exchange(rig, NEW_ADDRESS, false, "47 80");
        TEST_ASSERT_EQUAL(1, sent.size());
        EXPECT_TEXT(reply(NEW_ADDRESS, "C6"), sent[0]);
        TEST_ASSERT_FALSE(rig._device.programmingMode());

        TEST_ASSERT_EQUAL(0, exchange(rig, 0, true, "01 00").size());
        rig.run(3000);
        TEST_ASSERT_EQUAL(1, flash._programmed);
    }
    Rig rig(flash, {false});
    TEST_ASSERT_EQUAL_HEX16(NEW_ADDRESS, rig._device.address());
}

void test_serial_number_over_bus()
{
    RamFlash flash;
    Rig rig(flash, {false});
    rig.connect();
    rig._line.setTestAcknowledge(ACK);

    TEST_ASSERT_EQUAL(0, exchange(rig, 0, true, "03 DC 00 FA 12 34 56 79").size());
    std::vector<std::string> sent = exchange(rig, 0, true, "03 DC 00 FA 12 34 56 78");
    TEST_ASSERT_EQUAL(1, sent.size());
    EXPECT_TEXT(text(telegram(OWN, 0, true, hex("03 DD 00 FA 12 34 56 78 00 00 00 00"), 0xB0)), sent[0]);

    exchange(rig, 0, true, "03 DE 00 FA 12 34 56 79 10 F0 00 00 00 00");
    TEST_ASSERT_EQUAL_HEX16(OWN, rig._device.address());
    exchange(rig, 0, true, "03 DE 00 FA 12 34 56 78 10 F0 00 00 00 00");
    TEST_ASSERT_EQUAL_HEX16(NEW_ADDRESS, rig._device.address());
}

void test_connectionless_services()
{
    RamFlash flash;
    Rig rig(flash, {false});
    rig.connect();
    rig._line.setTestAcknowledge(ACK);

    const char *const pairs[][2] = {
        {"03 00", "03 40 03 10"},
        {"03 02", "03 7F"}, // type 2 does not exist
        {"03 D5 00 0B 10 01", "03 D6 00 0B 10 01 00 FA 12 34 56 78"},
        {"03 D5 00 0C 10 01", "03 D6 00 0C 10 01 00 FA"},
        {"03 D5 00 53 10 01", "03 D6 00 53 10 01 03 10"},
        {"03 D5 00 36 10 01", "03 D6 00 36 10 01 00"},
        {"03 D7 00 36 10 01 01", "03 D6 00 36 10 01 01"},
        {"03 D7 00 0C 10 01 00 01", "03 D6 00 0C 00 01"}, // read only
        {"03 D7 00 3A 10 01 07", "03 D6 00 3A 00 01"},    // not the address this way
        {"03 D5 01 3A 10 01", "03 D6 01 3A 00 01"},       // cEMI server object not over the bus
        {"03 D5 00 C8 10 01", "03 D6 00 C8 00 01"},
    };
    for (auto &pair : pairs)
    {
        std::vector<std::string> sent = exchange(rig, OWN, false, pair[0]);
        TEST_ASSERT_EQUAL_MESSAGE(1, sent.size(), pair[0]);
        EXPECT_TEXT(reply(OWN, pair[1]), sent[0]);
    }
    TEST_ASSERT_TRUE(rig._device.programmingMode());
    TEST_ASSERT_EQUAL(0, rig.received(L_DATA_IND).size()); // answered, so not also at the computer
}

void test_connection_rules()
{
    RamFlash flash;
    Rig rig(flash, {false});
    rig.connect();
    rig._line.setTestAcknowledge(ACK);

    TEST_ASSERT_EQUAL(0, exchange(rig, OWN, false, "80").size());
    TEST_ASSERT_EQUAL(2, exchange(rig, OWN, false, "43 00").size());
    TEST_ASSERT_EQUAL(0, exchange(rig, OWN, false, "C2").size());

    std::vector<std::string> sent = exchange(rig, OWN, false, "43 00"); // repeated packet: only T_ACK
    TEST_ASSERT_EQUAL(1, sent.size());
    EXPECT_TEXT(reply(OWN, "C2"), sent[0]);
    sent = exchange(rig, OWN, false, "53 00"); // sequence 4 instead of 1: T_NAK
    TEST_ASSERT_EQUAL(1, sent.size());
    EXPECT_TEXT(reply(OWN, "D3"), sent[0]);

    // A third party gets T_Disconnect, the connection stays.
    rig.clear();
    rig.inject(telegram(0x1009, OWN, false, hex("80"), 0xB0));
    rig.run(100);
    TEST_ASSERT_EQUAL(1, rig.sentOnBus().size());
    EXPECT_TEXT(text(telegram(OWN, 0x1009, false, hex("81"), 0xB0)), rig.sentOnBus()[0]);

    // Reply without T_ACK: repeated three times after three seconds each, then disconnected.
    sent = exchange(rig, OWN, false, "47 00");
    TEST_ASSERT_EQUAL(2, sent.size());
    EXPECT_TEXT(reply(OWN, "47 40 03 10"), sent[1]);
    rig._line.clearRecords();
    rig.run(13000);
    sent = rig.sentOnBus();
    TEST_ASSERT_EQUAL(4, sent.size());
    EXPECT_TEXT(reply(OWN, "47 40 03 10"), sent[2]);
    EXPECT_TEXT(reply(OWN, "81"), sent[3]);

    // Rest: disconnected after six seconds.
    exchange(rig, OWN, false, "80");
    rig._line.clearRecords();
    rig.run(6500);
    TEST_ASSERT_EQUAL(1, rig.sentOnBus().size());
    EXPECT_TEXT(reply(OWN, "81"), rig.sentOnBus()[0]);

    exchange(rig, OWN, false, "80");
    TEST_ASSERT_EQUAL(0, exchange(rig, OWN, false, "81").size());
    rig.run(7000);
    TEST_ASSERT_EQUAL(0, rig.sentOnBus().size());
}

// The computer itself has a connection to a device over the same address: its replies belong to it.
void test_host_connection_untouched()
{
    RamFlash flash;
    Rig rig(flash, {false});
    rig.connect();
    rig._line.setTestAcknowledge(ACK);

    size_t count = 0;
    for (const char *tpdu : {"C2", "43 40 07 B0", "C6", "81", "C3", "03 D6 00 0B 10 01 00", "03 40 07 B0"})
    {
        TEST_ASSERT_EQUAL_MESSAGE(0, exchange(rig, OWN, false, tpdu).size(), tpdu);
        TEST_ASSERT_EQUAL(++count, rig.received(L_DATA_IND).size());
    }

    // also while here the connection of another is open
    rig.inject(telegram(0x1009, OWN, false, hex("80")));
    TEST_ASSERT_EQUAL(0, exchange(rig, OWN, false, "43 40 07 B0").size());
    TEST_ASSERT_EQUAL(++count, rig.received(L_DATA_IND).size());
}

// ---- over the own interface ----

struct HostExchange
{
    bool _positive;
    std::vector<std::string> _indications;
};

HostExchange fromHost(Rig &rig, uint16_t destination, bool group, const char *tpdu)
{
    rig.clear();
    rig.sendCemi(cemi(L_DATA_REQ, 0, destination, group, hex(tpdu), 0xB0));
    rig.run(500);
    TEST_ASSERT_EQUAL_MESSAGE(1, rig.received(L_DATA_CON).size(), tpdu);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(L_DATA_CON, rig._messages[0]._body[0], "confirmation first");
    return {(rig._messages[0]._body[2] & 0x01) == 0, rig.received(L_DATA_IND)};
}

std::string indication(uint16_t source, uint16_t destination, bool group, const char *tpdu)
{
    return text(cemi(L_DATA_IND, source, destination, group, hex(tpdu), 0xB0));
}

void test_programming_over_usb()
{
    RamFlash flash;
    Rig rig(flash, {false});
    rig.connect();

    // without programming mode the broadcast has no receiver
    TEST_ASSERT_FALSE(fromHost(rig, 0, true, "01 00")._positive);

    rig._device.setProgrammingMode(true);
    TEST_ASSERT_FALSE(fromHost(rig, NEW_ADDRESS, false, "80")._positive); // 1. address free

    HostExchange result = fromHost(rig, 0, true, "01 00"); // 2.
    TEST_ASSERT_TRUE(result._positive);
    TEST_ASSERT_EQUAL(1, result._indications.size());
    EXPECT_TEXT(indication(OWN, 0, true, "01 40"), result._indications[0]);

    result = fromHost(rig, 0, true, "00 C0 10 F0"); // 3.
    TEST_ASSERT_TRUE(result._positive);
    TEST_ASSERT_EQUAL(0, result._indications.size());
    TEST_ASSERT_EQUAL_HEX16(NEW_ADDRESS, rig._device.address());

    TEST_ASSERT_TRUE(fromHost(rig, NEW_ADDRESS, false, "80")._positive); // 4.
    result = fromHost(rig, NEW_ADDRESS, false, "43 00");
    TEST_ASSERT_TRUE(result._positive);
    TEST_ASSERT_EQUAL(2, result._indications.size());
    EXPECT_TEXT(indication(NEW_ADDRESS, NEW_ADDRESS, false, "C2"), result._indications[0]);
    EXPECT_TEXT(indication(NEW_ADDRESS, NEW_ADDRESS, false, "43 40 03 10"), result._indications[1]);
    TEST_ASSERT_EQUAL(0, rig.sentOnBus().size()); // nothing goes onto the bus to the own address
    TEST_ASSERT_TRUE(fromHost(rig, NEW_ADDRESS, false, "C2")._positive);
    TEST_ASSERT_EQUAL(1, fromHost(rig, NEW_ADDRESS, false, "47 80")._indications.size());
    TEST_ASSERT_FALSE(rig._device.programmingMode());

    result = fromHost(rig, 0, true, "03 DC 00 FA 12 34 56 78");
    TEST_ASSERT_TRUE(result._positive);
    EXPECT_TEXT(indication(NEW_ADDRESS, 0, true, "03 DD 00 FA 12 34 56 78 00 00 00 00"), result._indications.at(0));

    rig.run(3000);
    TEST_ASSERT_EQUAL_HEX16(NEW_ADDRESS, stored(flash));
}

} // namespace

void runManagementTests()
{
    RUN_TEST(test_store);
    RUN_TEST(test_store_file_format);
    RUN_TEST(test_store_takes_over_legacy_sector);
    RUN_TEST(test_address_by_property);
    RUN_TEST(test_unassigned_as_delivered);
    RUN_TEST(test_programming_over_bus);
    RUN_TEST(test_serial_number_over_bus);
    RUN_TEST(test_connectionless_services);
    RUN_TEST(test_connection_rules);
    RUN_TEST(test_host_connection_untouched);
    RUN_TEST(test_programming_over_usb);
}
