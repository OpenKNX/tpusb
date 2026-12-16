#include "TPUsb/Hid/HidFrame.h"

#include <string.h>

namespace TPUsb
{
namespace Hid
{

namespace
{

// Packet types (p. 21), all other values are invalid.
constexpr uint8_t PACKET_SINGLE = 0x3;
constexpr uint8_t PACKET_PARTIAL = 0x4;
constexpr uint8_t PACKET_START = 0x5;
constexpr uint8_t PACKET_END = 0x6;

} // namespace

HidAssembler::Result HidAssembler::push(const uint8_t *report)
{
    uint8_t sequence = report[1] >> 4;
    uint8_t type = report[1] & 0x0F;
    size_t length = report[2];

    bool first = type == PACKET_SINGLE || type == PACKET_START;
    bool last = type == PACKET_SINGLE || type == PACKET_END;
    uint8_t expected = first ? 1 : (uint8_t)(_sequence + 1);

    bool valid = report[0] == REPORT_ID && (first || last || type == PACKET_PARTIAL) && length <= REPORT_DATA;
    if (valid && first) valid = length >= TRANSFER_HEADER && report[3] == 0x00 && report[4] == TRANSFER_HEADER;
    if (valid && !first) valid = _sequence != 0;
    if (valid) valid = sequence == expected && sequence <= REPORT_COUNT_MAX;

    if (!valid)
    {
        _sequence = 0;
        return Result::Dropped;
    }

    if (first) _length = 0;
    memcpy(_data + _length, report + 3, length);
    _length += length;
    _sequence = sequence;

    if (!last) return Result::Pending;

    _sequence = 0;
    return _length == TRANSFER_HEADER + bodyLength() ? Result::Complete : Result::Dropped;
}

size_t reportCount(size_t bodyLength)
{
    if (bodyLength > BODY_MAX) return 0;
    return (TRANSFER_HEADER + bodyLength + REPORT_DATA - 1) / REPORT_DATA;
}

void buildReport(uint8_t *report, size_t index, uint8_t protocol, uint8_t service, const uint8_t *body, size_t bodyLength)
{
    size_t count = reportCount(bodyLength);
    uint8_t type = count == 1 ? PACKET_SINGLE : (index == 0 ? PACKET_START : (index + 1 == count ? PACKET_END : PACKET_PARTIAL));

    memset(report, 0, REPORT_SIZE);
    report[0] = REPORT_ID;
    report[1] = (uint8_t)(((index + 1) << 4) | type);

    uint8_t *target = report + 3;
    size_t space = REPORT_DATA;
    size_t offset = 0; // in the body
    if (index == 0)
    {
        const uint8_t header[TRANSFER_HEADER] = {0x00, TRANSFER_HEADER, (uint8_t)(bodyLength >> 8), (uint8_t)bodyLength, protocol, service, 0x00, 0x00};
        memcpy(target, header, TRANSFER_HEADER);
        target += TRANSFER_HEADER;
        space -= TRANSFER_HEADER;
    }
    else
    {
        offset = index * REPORT_DATA - TRANSFER_HEADER;
    }

    size_t length = bodyLength - offset < space ? bodyLength - offset : space;
    memcpy(target, body + offset, length);
    report[2] = (uint8_t)((target - (report + 3)) + length);
}

} // namespace Hid
} // namespace TPUsb
