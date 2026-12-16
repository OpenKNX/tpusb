#pragma once
#include <stddef.h>
#include <stdint.h>

#include "TPUsb/Config.h"

namespace TPUsb
{

// Message codes (03_06_03 v01.04.02 §4.1.3.3 Table 4).
constexpr uint8_t L_DATA_REQ = 0x11;
constexpr uint8_t L_DATA_IND = 0x29;
constexpr uint8_t L_BUSMON_IND = 0x2B;
constexpr uint8_t L_DATA_CON = 0x2E;
constexpr uint8_t M_RESET_IND = 0xF0;
constexpr uint8_t M_RESET_REQ = 0xF1;
constexpr uint8_t M_PROP_WRITE_CON = 0xF5;
constexpr uint8_t M_PROP_WRITE_REQ = 0xF6;
constexpr uint8_t M_FUNC_PROP_COMMAND_REQ = 0xF8;
constexpr uint8_t M_FUNC_PROP_STATE_READ_REQ = 0xF9;
constexpr uint8_t M_FUNC_PROP_CON = 0xFA;
constexpr uint8_t M_PROP_READ_CON = 0xFB;
constexpr uint8_t M_PROP_READ_REQ = 0xFC;

constexpr size_t CEMI_L_DATA_MAX = 2 + 7 + 1 + MAX_APDU;

// Fields of a TP frame, standard or extended (03_02_02 v01.03.03 §2.2.4, §2.2.5).
struct TpFields
{
    uint16_t _source;
    uint16_t _destination;
    bool _group;
    uint8_t _priority;     // bits 3-2 of the control byte, in place
    uint8_t _length;       // octets after TPCI
    const uint8_t *_tpdu;  // TPCI/APCI and data, _length + 1 octets

    bool broadcast() const { return _group && _destination == 0; }
};

TpFields tpFields(const uint8_t *tp);

// Append the check octet over length octets; returns the new length.
size_t tpFinish(uint8_t *tp, size_t length);

// L_Data.req into a TP frame including check octet; tp holds TP_FRAME_MAX octets. 0: the message is unusable.
// The source address is always source (03_06_03 §4.1.5.3.3 p. 78: server with only one address).
size_t cemiToTp(const uint8_t *cemi, size_t length, uint16_t source, uint8_t *tp);

// TP frame into L_Data.ind or L_Data.con without additional info; cemi holds CEMI_L_DATA_MAX octets.
size_t tpToCemi(uint8_t code, const uint8_t *tp, bool error, uint8_t *cemi);

} // namespace TPUsb
