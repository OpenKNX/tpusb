#pragma once

// Test rig: the whole device without hardware (UsbServer) on the TPUART library, this on the chip emulator of an
// NCN5130, which sits on a line in the process. The clock is set, ticking is done by hand.

#include <Arduino.h>
#include <memory>
#include <stdio.h>
#include <string.h>
#include <string>
#include <unity.h>
#include <vector>

#include "TPUart/Emulator/Bus/Local.h"
#include "TPUart/Emulator/Ncn5120.h"
#include "TPUart/Interface/Emulator.h"
#include "TPUsb/Hid/UsbServer.h"

using namespace TPUsb;
using namespace TPUsb::Hid;
using Bytes = std::vector<uint8_t>;
using Line = TPUart::Emulator::Bus::Local;

constexpr uint16_t OWN = 0x10E6;   // 1.0.230
constexpr uint16_t OTHER = 0x1005; // 1.0.5
constexpr uint16_t GROUP = 0x0901;

// Identifier only for the tests; that of the firmware is in main.cpp, which is not built along here.
constexpr DeviceIdentity IDENTITY = {0x0000, 0x0000, "test", "test", 0x00FA, OWN};

inline Bytes hex(const char *text)
{
    Bytes bytes;
    unsigned value;
    int used;
    while (sscanf(text, " %2x%n", &value, &used) == 1)
    {
        bytes.push_back((uint8_t)value);
        text += used;
    }
    return bytes;
}

inline std::string text(const Bytes &bytes)
{
    std::string out;
    char part[4];
    for (uint8_t byte : bytes)
    {
        snprintf(part, sizeof(part), "%02X ", byte);
        out += part;
    }
    if (!out.empty()) out.pop_back();
    return out;
}

inline Bytes operator+(Bytes a, const Bytes &b)
{
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

inline Bytes fill(size_t count, uint8_t value)
{
    return Bytes(count, value);
}

// TP telegram with check octet; tpdu from TPCI.
inline Bytes telegram(uint16_t source, uint16_t destination, bool group, const Bytes &tpdu, uint8_t control = 0xBC)
{
    size_t size = tpdu.size() - 1;
    Bytes tp;
    uint8_t at = group ? 0x80 : 0x00;
    if (size <= 15)
        tp = {control, (uint8_t)(source >> 8), (uint8_t)source, (uint8_t)(destination >> 8), (uint8_t)destination, (uint8_t)(at | 0x60 | size)};
    else
        tp = {(uint8_t)(control & 0x7F), (uint8_t)(at | 0x60), (uint8_t)(source >> 8), (uint8_t)source, (uint8_t)(destination >> 8), (uint8_t)destination, (uint8_t)size};
    tp = tp + tpdu;
    uint8_t check = 0xFF;
    for (uint8_t byte : tp)
        check ^= byte;
    tp.push_back(check);
    return tp;
}

// cEMI telegram without additional info.
inline Bytes cemi(uint8_t code, uint16_t source, uint16_t destination, bool group, const Bytes &tpdu, uint8_t control = 0xBC)
{
    size_t size = tpdu.size() - 1;
    return Bytes{code, 0x00, (uint8_t)(size <= 15 ? control : control & 0x7F), (uint8_t)(group ? 0xE0 : 0x60), (uint8_t)(source >> 8), (uint8_t)source,
                 (uint8_t)(destination >> 8), (uint8_t)destination, (uint8_t)size} +
           tpdu;
}

// The storage in memory: the settings file (SettingsFile) and, for the adoption, the old sector.
class RamFlash : public SettingsFile
{
  public:
    struct Legacy : FlashSector
    {
        uint8_t _data[SIZE];
        Legacy() { memset(_data, 0xFF, SIZE); }
        const uint8_t *data() const override { return _data; }
    };

    Legacy _legacy;
    uint8_t _file[MAX] = {};
    size_t _length = 0;
    Read _state = Read::Missing; // what read() reports as long as nothing is written; afterwards Ok
    bool _failWrites = false;
    int _programmed = 0; // successful write operations

    Read read(uint8_t *data, size_t capacity, size_t &length) override
    {
        length = 0;
        if (_state != Read::Ok) return _state;
        length = _length < capacity ? _length : capacity;
        memcpy(data, _file, length);
        return Read::Ok;
    }
    bool write(const uint8_t *data, size_t length) override
    {
        if (_failWrites || length > MAX) return false;
        memcpy(_file, data, length);
        _length = length;
        _state = Read::Ok;
        _programmed++;
        return true;
    }
};

// Writes down every octet that the library gives to the chip.
class RecordingInterface : public TPUart::Interface::Emulator
{
  public:
    Bytes _written;
    using Emulator::Emulator;
    bool write(char value) override
    {
        bool accepted = Emulator::write(value);
        if (accepted) _written.push_back((uint8_t)value);
        return accepted;
    }
};

struct Message
{
    uint8_t _protocol;
    uint8_t _service;
    Bytes _body;
};

class Rig
{
  public:
    TPUart::Emulator::Ncn5120 _chip{TPUart::Emulator::Ncn5120::Variant::Ncn5130};
    Line _line;
    RecordingInterface _interface{_chip};
    Trace _trace;
    Device _device;
    UsbServer _server;
    HidAssembler _host;
    std::vector<Bytes> _reports; // all reports to the computer
    std::vector<Message> _messages;
    bool _reading = true;
    TPUart::DataLinkLayer *_other = nullptr; // second device on the line, runs along

    Rig(RamFlash &flash, TpLink::Options options, const DeviceIdentity &identity = IDENTITY) : _device(flash, &flash._legacy), _server(_interface, _device, _trace, options)
    {
        TPUart::Timer::instance().setInterval(0);
        const uint8_t chipId[4] = {0x12, 0x34, 0x56, 0x78};
        _line.attach(_chip);
        _device.begin(identity, chipId);
        _server.begin();
        _server.hostPresent(true);
    }

    ~Rig() { _line.detach(_chip); }

    // Runs until the connection is complete and forgets what happened on the way.
    void connect()
    {
        for (int i = 0; i < 100 && !_server.link().connected(); i++)
            run(100);
        TEST_ASSERT_TRUE_MESSAGE(_server.link().connected(), "TPUART not connected");
        run(50);
        clear();
    }

    void clear()
    {
        _messages.clear();
        _reports.clear();
        _line.clearRecords();
    }

    void run(uint32_t ms)
    {
        for (uint32_t i = 0; i < ms * 4; i++)
        {
            if (_other != nullptr)
            {
                _other->tick();
                _other->loop();
            }
            nativeClockUs() += 250;
            _server.link().tick();
            _server.loop();
            if (_reading) read();
        }
    }

    void read()
    {
        const uint8_t *report = _server.nextReport();
        if (report == nullptr) return;
        _reports.push_back(Bytes(report, report + REPORT_SIZE));
        HidAssembler::Result result = _host.push(report);
        _server.reportSent();
        TEST_ASSERT_TRUE_MESSAGE(result != HidAssembler::Result::Dropped, "device built an invalid report");
        if (result == HidAssembler::Result::Complete)
            _messages.push_back({_host.protocol(), _host.service(), Bytes(_host.body(), _host.body() + _host.bodyLength())});
    }

    // A single report, padded with zeros at the end.
    void report(const Bytes &bytes)
    {
        uint8_t data[REPORT_SIZE] = {};
        memcpy(data, bytes.data(), bytes.size());
        _server.receiveReport(data, micros());
    }

    void send(uint8_t protocol, uint8_t service, const Bytes &body)
    {
        uint8_t data[REPORT_SIZE];
        for (size_t i = 0; i < reportCount(body.size()); i++)
        {
            buildReport(data, i, protocol, service, body.data(), body.size());
            _server.receiveReport(data, micros());
        }
    }

    void sendCemi(const Bytes &body) { send(PROTOCOL_KNX, EMI_CEMI, body); }

    // Messages of a code, as text.
    std::vector<std::string> received(uint8_t code) const
    {
        std::vector<std::string> out;
        for (const Message &message : _messages)
            if (message._protocol == PROTOCOL_KNX && !message._body.empty() && message._body[0] == code) out.push_back(text(message._body));
        return out;
    }

    // Send cEMI, run briefly, return the only reply.
    std::string ask(const char *request)
    {
        _messages.clear();
        sendCemi(hex(request));
        run(5);
        if (_messages.size() != 1) return "answers: " + std::to_string(_messages.size());
        return text(_messages[0]._body);
    }

    void inject(const Bytes &tp)
    {
        TEST_ASSERT_TRUE_MESSAGE(_line.injectTelegram(tp.data(), (uint16_t)tp.size()), "line busy");
        run(30 + (uint32_t)tp.size());
    }

    // Telegrams that the device has put on the line.
    std::vector<std::string> sentOnBus() const
    {
        std::vector<std::string> out;
        for (size_t i = 0; i < _line.records(); i++)
        {
            const Line::Record *record = _line.record(i);
            if (record->_kind == Line::RecordKind::Telegram && record->_origin != Line::ORIGIN_TEST)
                out.push_back(text(Bytes(record->_data, record->_data + record->_length)));
        }
        return out;
    }

    // Last acknowledgement on the line, FFh = nobody.
    uint8_t lastAcknowledge() const
    {
        for (size_t i = _line.records(); i > 0; i--)
            if (_line.record(i - 1)->_kind == Line::RecordKind::Acknowledge) return _line.record(i - 1)->_data[0];
        return 0xFF;
    }

    std::string trace()
    {
        std::string out;
        char line[Trace::LINE_SIZE];
        while (size_t length = _trace.nextLine(line))
            out.append(line, length);
        return out;
    }
};

#define EXPECT_TEXT(expected, actual) TEST_ASSERT_EQUAL_STRING(std::string(expected).c_str(), std::string(actual).c_str())
