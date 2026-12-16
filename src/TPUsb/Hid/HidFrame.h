#pragma once
#include <stddef.h>
#include <stdint.h>

namespace TPUsb
{
namespace Hid
{

// HID frame of the KNX USB interface (09_03 v01.04.04 §3.4, p. 19-25):
//   Report:  01h | sequence (4 bits), type (4 bits) | data length | 61 octets, padded with 00h
//   Header in the first report: 00h 08h | body length (2) | protocol | service or EMI | manufacturer (2)
constexpr size_t REPORT_SIZE = 64;
constexpr size_t REPORT_DATA = 61;
constexpr size_t REPORT_COUNT_MAX = 5; // sequence number 1 to 5 (p. 21)
constexpr size_t TRANSFER_HEADER = 8;
constexpr size_t BODY_MAX = REPORT_COUNT_MAX * REPORT_DATA - TRANSFER_HEADER;
constexpr uint8_t REPORT_ID = 0x01;

constexpr uint8_t PROTOCOL_KNX = 0x01;     // service = EMI type
constexpr uint8_t PROTOCOL_FEATURE = 0x0F; // service = device feature service

constexpr uint8_t EMI_CEMI = 0x03;

// Assembles reports into a message. An error discards the report and the message in progress, a
// new start aborts an open one (p. 22).
class HidAssembler
{
  private:
    uint8_t _data[TRANSFER_HEADER + BODY_MAX] = {};
    size_t _length = 0;
    uint8_t _sequence = 0; // last accepted, 0 = no message open

  public:
    enum class Result : uint8_t
    {
        Pending, // reports are still missing
        Complete,
        Dropped,
    };

    Result push(const uint8_t *report);
    void clear() { _sequence = 0; }

    // Valid after Complete until the next push().
    uint8_t protocol() const { return _data[4]; }
    uint8_t service() const { return _data[5]; }
    uint16_t manufacturer() const { return (uint16_t)((_data[6] << 8) | _data[7]); }
    const uint8_t *body() const { return _data + TRANSFER_HEADER; }
    size_t bodyLength() const { return (size_t)((_data[2] << 8) | _data[3]); }
};

// Number of reports of a message, 0 if it does not fit into five.
size_t reportCount(size_t bodyLength);

// Builds report index (from 0) of a message; report holds REPORT_SIZE octets.
void buildReport(uint8_t *report, size_t index, uint8_t protocol, uint8_t service, const uint8_t *body, size_t bodyLength);

} // namespace Hid
} // namespace TPUsb
