// HID frames, device features, local management. Reports with page references come from the test cases of the
// specification (09_03 v01.04.04 §3.6 p. 39-54).
#include "Rig.h"
#include "tests.h"

namespace
{

using Result = HidAssembler::Result;

Result push(HidAssembler &assembler, const char *report)
{
    Bytes bytes = hex(report);
    bytes.resize(REPORT_SIZE);
    return assembler.push(bytes.data());
}

void test_report_rules()
{
    HidAssembler assembler;
    TEST_ASSERT_TRUE(push(assembler, "01 13 09 00 08 00 01 0F 01 00 00 03") == Result::Complete);
    TEST_ASSERT_EQUAL_HEX8(0x0F, assembler.protocol());
    TEST_ASSERT_EQUAL_HEX8(0x03, assembler.body()[0]);

    const char *const invalid[] = {
        "02 13 09 00 08 00 01 0F 01 00 00 03", // report ID
        "01 03 09 00 08 00 01 0F 01 00 00 03", // sequence 0
        "01 23 09 00 08 00 01 0F 01 00 00 03", // single report with sequence 2
        "01 10 09 00 08 00 01 0F 01 00 00 03", // packet type 0
        "01 17 09 00 08 00 01 0F 01 00 00 03", // packet type 7
        "01 13 3E 00 08 00 36 0F 01 00 00 03", // data length 62
        "01 13 07 00 08 00 01 0F 01 00 00 03", // shorter than the header
        "01 13 09 01 08 00 01 0F 01 00 00 03", // protocol version
        "01 13 09 00 09 00 01 0F 01 00 00 03", // header length
        "01 13 09 00 08 00 02 0F 01 00 00 03", // body shorter than announced
        "01 13 0A 00 08 00 01 0F 01 00 00 03", // body longer than announced
        "01 24 3D",                            // continuation without start
        "01 26 01",
    };
    for (const char *report : invalid)
        TEST_ASSERT_TRUE_MESSAGE(push(assembler, report) == Result::Dropped, report);
    TEST_ASSERT_TRUE(push(assembler, "01 13 09 00 08 00 01 0F 01 00 00 03") == Result::Complete);
}

void test_split_messages()
{
    uint8_t body[BODY_MAX];
    for (size_t i = 0; i < BODY_MAX; i++)
        body[i] = (uint8_t)(i * 7 + 1);

    for (size_t length = 0; length <= BODY_MAX; length++)
    {
        HidAssembler assembler;
        size_t count = reportCount(length);
        for (size_t i = 0; i < count; i++)
        {
            uint8_t report[REPORT_SIZE];
            buildReport(report, i, PROTOCOL_KNX, EMI_CEMI, body, length);
            TEST_ASSERT_TRUE(assembler.push(report) == (i + 1 == count ? Result::Complete : Result::Pending));
        }
        TEST_ASSERT_EQUAL(length, assembler.bodyLength());
        if (length > 0) TEST_ASSERT_EQUAL_HEX8_ARRAY(body, assembler.body(), length);
    }
    TEST_ASSERT_EQUAL(1, reportCount(53));
    TEST_ASSERT_EQUAL(2, reportCount(54));
    TEST_ASSERT_EQUAL(5, reportCount(BODY_MAX));
    TEST_ASSERT_EQUAL(0, reportCount(BODY_MAX + 1));
}

void test_split_errors()
{
    uint8_t body[200] = {};
    uint8_t reports[4][REPORT_SIZE];
    for (size_t i = 0; i < 4; i++)
        buildReport(reports[i], i, PROTOCOL_KNX, EMI_CEMI, body, sizeof(body));

    HidAssembler assembler;
    assembler.push(reports[0]);
    TEST_ASSERT_TRUE(assembler.push(reports[2]) == Result::Dropped); // report 2 is missing
    TEST_ASSERT_TRUE(assembler.push(reports[3]) == Result::Dropped); // the rest is lost too

    assembler.push(reports[0]);
    assembler.push(reports[1]);
    assembler.push(reports[0]); // a new start aborts the open message
    assembler.push(reports[1]);
    assembler.push(reports[2]);
    TEST_ASSERT_TRUE(assembler.push(reports[3]) == Result::Complete);

    assembler.push(reports[0]);
    TEST_ASSERT_TRUE(push(assembler, "01 13 09 00 08 00 01 0F 01 00 00 03") == Result::Complete);
    TEST_ASSERT_TRUE(assembler.push(reports[1]) == Result::Dropped);
}

std::string feature(Rig &rig, const char *body, uint8_t service = 1)
{
    rig._messages.clear();
    rig.send(PROTOCOL_FEATURE, service, hex(body));
    rig.run(5);
    if (rig._messages.empty()) return "";
    TEST_ASSERT_EQUAL(1, rig._messages.size());
    TEST_ASSERT_EQUAL_HEX8(PROTOCOL_FEATURE, rig._messages[0]._protocol);
    TEST_ASSERT_EQUAL_HEX8(2, rig._messages[0]._service);
    return text(rig._messages[0]._body);
}

void test_features()
{
    RamFlash flash;
    Rig rig(flash, {false});
    rig._line.setBusVoltage(false);
    EXPECT_TEXT("03 00", feature(rig, "03"));
    rig._line.setBusVoltage(true);
    rig.connect();

    EXPECT_TEXT("01 00 04", feature(rig, "01")); // cEMI only
    EXPECT_TEXT("02 03 10", feature(rig, "02"));
    EXPECT_TEXT("03 01", feature(rig, "03"));
    EXPECT_TEXT("04 00 FA", feature(rig, "04"));
    EXPECT_TEXT("05 03", feature(rig, "05"));
    for (int i = 0; i < 20; i++)
        EXPECT_TEXT("01 00 04", feature(rig, "01"));

    EXPECT_TEXT("", feature(rig, "06"));
    EXPECT_TEXT("", feature(rig, "FF"));
    EXPECT_TEXT("", feature(rig, ""));
    for (uint8_t service : {0, 2, 3, 4, 5})
        EXPECT_TEXT("", feature(rig, "03", service));
    EXPECT_TEXT("", feature(rig, "05 01", 3)); // set to EMI1
    EXPECT_TEXT("", feature(rig, "05 03", 3));
    EXPECT_TEXT("05 03", feature(rig, "05"));
}

// Test case 3.6.4.4 p. 53, steps 18 to 25, octet by octet.
void test_bus_status_testcase()
{
    RamFlash flash;
    Rig rig(flash, {false});
    rig.connect();

    const char *const steps[][3] = {
        {"01 13 09 00 08 00 01 0F 01 00 00 03", "01 13 0A 00 08 00 02 0F 02 00 00 03 01", nullptr},
        {"01 13 10 00 08 00 08 01 03 00 00 F6 00 08 01 34 10 01 FF", "01 13 0F 00 08 00 07 01 03 00 00 F5 00 08 01 34 10 01",
         "01 13 0A 00 08 00 02 0F 04 00 00 03 00"},
        {"01 13 10 00 08 00 08 01 03 00 00 F6 00 08 01 34 10 01 00", "01 13 0F 00 08 00 07 01 03 00 00 F5 00 08 01 34 10 01",
         "01 13 0A 00 08 00 02 0F 04 00 00 03 01"},
    };
    for (auto &step : steps)
    {
        rig._reports.clear();
        rig.report(hex(step[0]));
        rig.run(5);
        TEST_ASSERT_EQUAL(step[2] ? 2 : 1, rig._reports.size());
        for (size_t i = 0; i < rig._reports.size(); i++)
        {
            Bytes expected = hex(step[i + 1]);
            expected.resize(REPORT_SIZE);
            EXPECT_TEXT(text(expected), text(rig._reports[i]));
        }
    }
}

void test_foreign_messages_ignored()
{
    RamFlash flash;
    Rig rig(flash, {false});
    rig.connect();

    rig.send(PROTOCOL_KNX, 1, hex("4C 02 01 16"));                            // EMI1
    rig.send(PROTOCOL_KNX, 2, hex("A7"));                                     // EMI2
    rig.send(0x02, 3, hex("FC 00 00 01 0B 10 01"));                           // other protocol
    rig.report(hex("01 13 0F 00 08 00 07 01 03 00 FA FC 00 00 01 0B 10 01")); // manufacturer-specific
    rig.sendCemi(hex("55 00"));                                               // unknown code
    rig.sendCemi(hex("2B 00"));
    rig.sendCemi(hex("FC 00 00")); // too short
    rig.sendCemi(Bytes());
    rig.run(20);
    TEST_ASSERT_EQUAL(0, rig._messages.size());
}

void test_properties()
{
    RamFlash flash;
    Rig rig(flash, {false});
    rig.connect();

    const char *const pairs[][2] = {
        {"FC 00 00 01 01 10 01", "FB 00 00 01 01 10 01 00 00"},
        {"FC 00 08 01 01 10 01", "FB 00 08 01 01 10 01 00 08"},
        {"FC 00 00 01 0B 10 01", "FB 00 00 01 0B 10 01 00 FA 12 34 56 78"},
        {"FC 00 00 01 0C 10 01", "FB 00 00 01 0C 10 01 00 FA"},
        {"FC 00 00 01 38 10 01", "FB 00 00 01 38 10 01 00 FE"},
        {"FC 00 00 01 39 10 01", "FB 00 00 01 39 10 01 10"},
        {"FC 00 00 01 3A 10 01", "FB 00 00 01 3A 10 01 E6"},
        {"FC 00 08 01 39 10 01", "FB 00 08 01 39 10 01 10"},
        {"FC 00 00 01 47 20 01", "FB 00 00 01 47 20 01 00 00 00 08"},
        {"FC 00 00 01 47 10 00", "FB 00 00 01 47 10 00 00 02"}, // start index 0: count
        {"FC 00 00 01 47 10 02", "FB 00 00 01 47 10 02 00 08"},
        {"FC 00 00 01 53 10 01", "FB 00 00 01 53 10 01 03 10"},
        {"FC 00 08 01 33 10 01", "FB 00 08 01 33 10 01 00 02"},
        {"FC 00 08 01 34 10 01", "FB 00 08 01 34 10 01 00"},
        {"FC 00 08 01 35 10 01", "FB 00 08 01 35 10 01 00 02"},
        {"FC 00 08 01 36 20 01", "FB 00 08 01 36 20 01 03 04"},
        {"FC 00 08 01 40 10 01", "FB 00 08 01 40 10 01 00 03"},
        // Error: count 0, same start index, one octet error code (03_06_03 p. 109)
        {"FC 00 00 01 C8 10 01", "FB 00 00 01 C8 00 01 07"},
        {"FC 00 06 01 01 10 01", "FB 00 06 01 01 00 01 07"},
        {"FC 00 00 02 0B 10 01", "FB 00 00 02 0B 00 01 07"}, // instance 2
        {"FC 00 00 01 0B 10 02", "FB 00 00 01 0B 00 02 09"},
        {"FC 00 00 01 0B 20 01", "FB 00 00 01 0B 00 01 09"},
        {"FC 00 00 01 0B 00 01", "FB 00 00 01 0B 00 01 09"},
        {"F6 00 00 01 0B 10 01 00 FA 00 00 00 01", "F5 00 00 01 0B 00 01 05"},
        {"F6 00 08 01 34 10 01", "F5 00 08 01 34 00 01 08"},
        {"F6 00 08 01 34 10 01 00 00", "F5 00 08 01 34 00 01 08"},
        {"F6 00 08 01 34 10 01 02", "F5 00 08 01 34 00 01 06"}, // Raw
        {"F6 00 08 01 34 10 01 06", "F5 00 08 01 34 00 01 06"}, // cEMI Transport Layer
        {"F6 00 08 01 34 10 01 07", "F5 00 08 01 34 00 01 01"},
        {"F6 00 00 01 36 10 01 02", "F5 00 00 01 36 00 01 01"},
        {"F6 00 08 01 C8 10 01 00", "F5 00 08 01 C8 00 01 07"},
        // no function properties
        {"F8 00 00 01 05 00 01", "FA 00 00 01 05"},
        {"F9 00 00 01 05 00", "FA 00 00 01 05"},
    };
    for (auto &pair : pairs)
        EXPECT_TEXT(pair[1], rig.ask(pair[0]));
}

// Every value comes from the passed identifier, none is built in.
void test_identity()
{
    RamFlash flash;
    Rig rig(flash, {false}, {0x0000, 0x0000, "test", "test", 0x1234, 0x2305});
    rig.connect();
    EXPECT_TEXT("04 12 34", feature(rig, "04"));
    EXPECT_TEXT("FB 00 00 01 0C 10 01 12 34", rig.ask("FC 00 00 01 0C 10 01"));
    EXPECT_TEXT("FB 00 00 01 0B 10 01 12 34 12 34 56 78", rig.ask("FC 00 00 01 0B 10 01"));
    EXPECT_TEXT("FB 00 00 01 39 10 01 23", rig.ask("FC 00 00 01 39 10 01"));
    EXPECT_TEXT("FB 00 00 01 3A 10 01 05", rig.ask("FC 00 00 01 3A 10 01"));
}

void test_reset()
{
    RamFlash flash;
    Rig rig(flash, {false});
    rig.connect();
    rig.ask("F6 00 08 01 34 10 01 01");
    rig.run(200);
    rig.clear();

    rig.sendCemi(hex("F1"));
    rig.run(3000);
    TEST_ASSERT_EQUAL(1, rig.received(M_RESET_IND).size());
    EXPECT_TEXT("F0", text(rig._messages[0]._body));
    TEST_ASSERT_EQUAL_HEX8(COMM_MODE_LINK, rig._device.commMode());
    TEST_ASSERT_TRUE(rig._server.busStatus());
    TEST_ASSERT_FALSE(rig._chip.busMonitor());
}

void test_trace()
{
    Trace trace;
    uint8_t report[REPORT_SIZE] = {0x01, 0x13, 0x09, 0x00, 0x08, 0x00, 0x01, 0x0F, 0x01, 0x00, 0x00, 0x03};
    char line[Trace::LINE_SIZE];

    trace.report(true, 1234, report);
    size_t length = trace.nextLine(line);
    EXPECT_TEXT("1234 H>D [64] 01 13 09 00 08 00 01 0F 01 00 00 03\r\n", std::string(line, length));

    memset(report, 0xFF, sizeof(report));
    trace.report(false, 2000000000u, report); // across the overflow of micros()
    trace.report(false, 4000000000u, report);
    trace.report(false, 10, report);
    trace.nextLine(line);
    trace.nextLine(line);
    length = trace.nextLine(line);
    TEST_ASSERT_TRUE(length <= Trace::LINE_SIZE);
    TEST_ASSERT_EQUAL(0, strncmp(line, "4294967306 D>H [64] FF", 22));

    for (int i = 0; i < 200; i++)
        trace.event("number %d.", i);
    std::string all;
    while ((length = trace.nextLine(line)) > 0)
        all.append(line, length);
    TEST_ASSERT_TRUE(all.find("# lost 40\r\n") != std::string::npos);
    TEST_ASSERT_TRUE(all.find("number 39.") == std::string::npos);
    TEST_ASSERT_TRUE(all.find("number 40.\r\n") != std::string::npos);
    TEST_ASSERT_TRUE(all.find("number 199.\r\n") != std::string::npos);
}

} // namespace

void runProtocolTests()
{
    RUN_TEST(test_report_rules);
    RUN_TEST(test_split_messages);
    RUN_TEST(test_split_errors);
    RUN_TEST(test_features);
    RUN_TEST(test_bus_status_testcase);
    RUN_TEST(test_foreign_messages_ignored);
    RUN_TEST(test_properties);
    RUN_TEST(test_identity);
    RUN_TEST(test_reset);
    RUN_TEST(test_trace);
}
