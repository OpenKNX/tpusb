#include "TPUsb/Cemi.h"

#include <string.h>

namespace TPUsb
{

namespace
{

constexpr uint8_t STANDARD_FRAME = 0x80; // FT: same position in the TP control byte and in cEMI Control Field 1
constexpr uint8_t GROUP_ADDRESS = 0x80;
constexpr uint8_t PRIORITY = 0x0C;

} // namespace

TpFields tpFields(const uint8_t *tp)
{
    bool standard = (tp[0] & STANDARD_FRAME) != 0;
    const uint8_t *addresses = tp + (standard ? 1 : 2);

    TpFields fields;
    fields._source = (uint16_t)((addresses[0] << 8) | addresses[1]);
    fields._destination = (uint16_t)((addresses[2] << 8) | addresses[3]);
    fields._group = (tp[standard ? 5 : 1] & GROUP_ADDRESS) != 0;
    fields._priority = tp[0] & PRIORITY;
    fields._length = standard ? (uint8_t)(tp[5] & 0x0F) : tp[6];
    fields._tpdu = tp + (standard ? 6 : 7);
    return fields;
}

size_t tpFinish(uint8_t *tp, size_t length)
{
    uint8_t check = 0xFF;
    for (size_t i = 0; i < length; i++)
        check ^= tp[i];
    tp[length] = check;
    return length + 1;
}

size_t cemiToTp(const uint8_t *cemi, size_t length, uint16_t source, uint8_t *tp)
{
    if (length < 2) return 0;
    size_t at = 2 + (size_t)cemi[1]; // skip additional info, there is none for TP (p. 62)
    if (length < at + 8) return 0;

    const uint8_t *service = cemi + at;
    uint8_t size = service[6];
    if (size > MAX_APDU || length != at + 8 + size) return 0;

    // If the standard frame type needs more than 15 octets, only the extended frame remains.
    bool standard = (service[0] & STANDARD_FRAME) != 0 && size <= 15;
    uint8_t priority = service[0] & PRIORITY;
    size_t used = 0;

    if (standard)
        tp[used++] = (uint8_t)(0xB0 | priority);
    else
    {
        tp[used++] = (uint8_t)(0x30 | priority);
        tp[used++] = service[1]; // address type, hop count, EFF
    }
    tp[used++] = (uint8_t)(source >> 8);
    tp[used++] = (uint8_t)source;
    tp[used++] = service[4];
    tp[used++] = service[5];
    tp[used++] = standard ? (uint8_t)((service[1] & 0xF0) | size) : size;
    memcpy(tp + used, service + 7, (size_t)size + 1);
    return tpFinish(tp, used + size + 1);
}

size_t tpToCemi(uint8_t code, const uint8_t *tp, bool error, uint8_t *cemi)
{
    TpFields fields = tpFields(tp);
    bool standard = (tp[0] & STANDARD_FRAME) != 0;

    cemi[0] = code;
    cemi[1] = 0;
    cemi[2] = (uint8_t)((tp[0] & 0xBC) | (error ? 0x01 : 0x00)); // FT, repeat and priority are in the same place
    cemi[3] = standard ? (uint8_t)(tp[5] & 0xF0) : tp[1];
    memcpy(cemi + 4, tp + (standard ? 1 : 2), 4);
    cemi[8] = fields._length;
    memcpy(cemi + 9, fields._tpdu, (size_t)fields._length + 1);
    return 10 + (size_t)fields._length;
}

} // namespace TPUsb
