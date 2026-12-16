#include "TPUsb/Device.h"

#include <string.h>

namespace TPUsb
{

namespace
{

// Device object (03_05_01 v01.10.01 §4.3, 03_06_03 Table 15 p. 114).
constexpr uint8_t PID_OBJECT_TYPE = 1;
constexpr uint8_t PID_SERIAL_NUMBER = 11;
constexpr uint8_t PID_MANUFACTURER_ID = 12;
constexpr uint8_t PID_PROGMODE = 54;
constexpr uint8_t PID_MAX_APDU_LENGTH = 56;
constexpr uint8_t PID_SUBNET_ADDR = 57; // in the cEMI server object PID_CEMI_SERVER_SNA, same address
constexpr uint8_t PID_DEVICE_ADDR = 58; // in the cEMI server object PID_CEMI_SERVER_DEVICE_ADDRESS
constexpr uint8_t PID_IO_LIST = 71;
constexpr uint8_t PID_DEVICE_DESCRIPTOR = 83;

// cEMI server object (03_05_01 §4.7, 03_06_03 Table 16 p. 115). PID_TIME_BASE (55) belongs to the extended
// timestamp, which does not exist here.
constexpr uint8_t PID_MEDIUM_TYPE = 51;
constexpr uint8_t PID_COMM_MODE = 52;
constexpr uint8_t PID_MEDIUM_AVAILABILITY = 53;
constexpr uint8_t PID_ADD_INFO_TYPES = 54;
constexpr uint8_t PID_COMM_MODES_SUPPORTED = 64;

// Additionally in network mode: APDU lengths of the interface (03_05_01 §4.7.16 p. 123 and tunnelling 03_08_04 v01.07.01
// p. 16: the same number as in the tunnelling DIB).
constexpr uint8_t PID_MAX_INTERFACE_APDU_LENGTH = 68;
constexpr uint8_t PID_MAX_LOCAL_APDU_LENGTH = 69;

// KNXnet/IP parameter object (03_08_03 v01.06.02 §2.5, summary in docs/agents/UsbCemi.md). Read only, except for the
// address (PID 52, same as in the device object).
constexpr uint8_t PID_PROJECT_INSTALLATION_ID = 51;
constexpr uint8_t PID_KNX_INDIVIDUAL_ADDRESS = 52;
constexpr uint8_t PID_ADDITIONAL_INDIVIDUAL_ADDRESSES = 53;
constexpr uint8_t PID_CURRENT_IP_ASSIGNMENT_METHOD = 54;
constexpr uint8_t PID_IP_ASSIGNMENT_METHOD = 55;
constexpr uint8_t PID_IP_CAPABILITIES = 56;
constexpr uint8_t PID_CURRENT_IP_ADDRESS = 57;
constexpr uint8_t PID_CURRENT_SUBNET_MASK = 58;
constexpr uint8_t PID_CURRENT_DEFAULT_GATEWAY = 59;
constexpr uint8_t PID_IP_ADDRESS = 60;
constexpr uint8_t PID_SUBNET_MASK = 61;
constexpr uint8_t PID_DEFAULT_GATEWAY = 62;
constexpr uint8_t PID_DHCP_BOOTP_SERVER = 63;
constexpr uint8_t PID_MAC_ADDRESS = 64;
constexpr uint8_t PID_SYSTEM_SETUP_MULTICAST_ADDRESS = 65;
constexpr uint8_t PID_ROUTING_MULTICAST_ADDRESS = 66;
constexpr uint8_t PID_TTL = 67;
constexpr uint8_t PID_KNXNETIP_DEVICE_CAPABILITIES = 68;
constexpr uint8_t PID_KNXNETIP_DEVICE_STATE = 69;
constexpr uint8_t PID_FRIENDLY_NAME = 76;
constexpr uint8_t PID_TUNNELLING_ADDRESSES = 79;

constexpr uint32_t SYSTEM_SETUP_MULTICAST = 0xE000170C; // 224.0.23.12
constexpr size_t FRIENDLY_NAME_SIZE = 30;

constexpr uint16_t MEDIUM_TP1 = 0x0002;           // DPT_Media 22.1000, bit 1
constexpr uint16_t MODES_LINK_BUSMONITOR = 0x0003;

} // namespace

void Device::begin(const DeviceIdentity &identity, const uint8_t *chipId)
{
    _manufacturer = identity._knxManufacturer;
    _serial[0] = (uint8_t)(_manufacturer >> 8);
    _serial[1] = (uint8_t)(_manufacturer & 0xFF);
    memcpy(_serial + 2, chipId, SERIAL_SIZE - 2);
    _address = _store.load(identity._defaultAddress);
}

void Device::setAddress(uint16_t address)
{
    if (address == _address) return;
    _address = address;
    _store.save(address);
}

bool Device::find(uint16_t objectType, uint8_t pid, Value &value) const
{
    value._size = 1;
    value._count = 1;
    value._writable = false;

    auto octet = [&value](uint8_t data, bool writable) {
        value._data[0] = data;
        value._writable = writable;
        return true;
    };
    auto word = [&value](uint16_t data) {
        value._data[0] = (uint8_t)(data >> 8);
        value._data[1] = (uint8_t)data;
        value._size = 2;
        return true;
    };
    auto address = [&value](uint32_t data) {
        for (size_t i = 0; i < 4; i++)
            value._data[i] = (uint8_t)(data >> (24 - 8 * i));
        value._size = 4;
        return true;
    };

    // Applies to both objects; in the cEMI server object 03_05_01 §4.7.6/§4.7.7 p. 114-117.
    if (objectType == OBJECT_DEVICE || objectType == OBJECT_CEMI_SERVER || (objectType == OBJECT_KNXNETIP && _network != nullptr))
    {
        if (pid == PID_OBJECT_TYPE) return word(objectType);
    }
    if (objectType == OBJECT_DEVICE || objectType == OBJECT_CEMI_SERVER)
    {
        if (pid == PID_SUBNET_ADDR) return octet((uint8_t)(_address >> 8), true);
        if (pid == PID_DEVICE_ADDR) return octet((uint8_t)_address, true);
    }

    if (objectType == OBJECT_DEVICE)
    {
        switch (pid)
        {
            case PID_SERIAL_NUMBER:
                memcpy(value._data, _serial, SERIAL_SIZE);
                value._size = SERIAL_SIZE;
                return true;
            case PID_MANUFACTURER_ID:
                return word(_manufacturer);
            case PID_PROGMODE:
                return octet(_programmingMode ? 1 : 0, true);
            case PID_MAX_APDU_LENGTH:
                return word(MAX_APDU);
            case PID_IO_LIST:
                word(OBJECT_DEVICE);
                value._data[2] = 0;
                value._data[3] = OBJECT_CEMI_SERVER;
                value._count = 2;
                if (_network != nullptr)
                {
                    value._data[4] = 0;
                    value._data[5] = OBJECT_KNXNETIP;
                    value._count = 3;
                }
                return true;
            case PID_DEVICE_DESCRIPTOR:
                return word(TPUSB_MASK);
            default:
                return false;
        }
    }

    if (objectType == OBJECT_CEMI_SERVER)
    {
        switch (pid)
        {
            case PID_MEDIUM_TYPE:
                return word(MEDIUM_TP1);
            case PID_COMM_MODE:
                return octet(_commMode, true);
            case PID_MEDIUM_AVAILABILITY:
                return word(_mediumAvailable ? MEDIUM_TP1 : 0);
            case PID_ADD_INFO_TYPES:
                value._data[0] = 0x03; // bus monitor error flags
                value._data[1] = 0x04; // timestamp relative
                value._count = 2;
                return true;
            case PID_COMM_MODES_SUPPORTED:
                return word(MODES_LINK_BUSMONITOR);
            case PID_MAX_INTERFACE_APDU_LENGTH:
            case PID_MAX_LOCAL_APDU_LENGTH:
                return _network != nullptr && word(MAX_APDU);
            default:
                return false;
        }
    }

    if (objectType == OBJECT_KNXNETIP && _network != nullptr)
    {
        switch (pid)
        {
            case PID_PROJECT_INSTALLATION_ID:
                return word(0);
            case PID_KNX_INDIVIDUAL_ADDRESS:
                value._writable = true;
                return word(_address);
            case PID_ADDITIONAL_INDIVIDUAL_ADDRESSES:
                value._size = 2;
                value._count = 0; // the device has only its own address
                return true;
            case PID_CURRENT_IP_ASSIGNMENT_METHOD:
            case PID_IP_ASSIGNMENT_METHOD:
                return octet(IP_ASSIGNMENT_AUTOIP, false);
            case PID_IP_CAPABILITIES:
                return octet(IP_CAPABILITY_AUTOIP, false);
            case PID_CURRENT_IP_ADDRESS:
            case PID_IP_ADDRESS:
                return address(_network->_address);
            case PID_CURRENT_SUBNET_MASK:
            case PID_SUBNET_MASK:
                return address(_network->_mask);
            case PID_CURRENT_DEFAULT_GATEWAY:
            case PID_DEFAULT_GATEWAY:
            case PID_DHCP_BOOTP_SERVER:
            case PID_ROUTING_MULTICAST_ADDRESS: // no routing
                return address(0);
            case PID_MAC_ADDRESS:
                memcpy(value._data, _network->_mac, sizeof(_network->_mac));
                value._size = sizeof(_network->_mac);
                return true;
            case PID_SYSTEM_SETUP_MULTICAST_ADDRESS:
                return address(SYSTEM_SETUP_MULTICAST);
            case PID_TTL:
                return octet(16, false);
            case PID_KNXNETIP_DEVICE_CAPABILITIES:
                return word(0x0003); // device management and tunnelling
            case PID_KNXNETIP_DEVICE_STATE:
                return octet(_mediumAvailable ? 0x00 : 0x01, false); // bit 0: KNX side faulty
            case PID_FRIENDLY_NAME:
                memset(value._data, 0, FRIENDLY_NAME_SIZE);
                strncpy(reinterpret_cast<char *>(value._data), _network->_name, FRIENDLY_NAME_SIZE);
                value._count = FRIENDLY_NAME_SIZE;
                return true;
            case PID_TUNNELLING_ADDRESSES:
                return octet(0x00, false); // entry 0: the own address
            default:
                return false;
        }
    }
    return false;
}

PropertyError Device::read(uint16_t objectType, uint8_t pid, uint8_t count, uint16_t start, uint8_t *out, size_t &length) const
{
    length = 0;

    Value value;
    if (!find(objectType, pid, value)) return PropertyError::Void;
    if (count == 0) return PropertyError::IndexRange;

    if (start == 0)
    {
        if (count != 1) return PropertyError::IndexRange;
        out[0] = 0;
        out[1] = value._count;
        length = 2;
        return PropertyError::None;
    }
    if ((size_t)start + count - 1 > value._count) return PropertyError::IndexRange;

    length = (size_t)count * value._size;
    memcpy(out, value._data + (size_t)(start - 1) * value._size, length);
    return PropertyError::None;
}

// Order of checks as in 03_06_03 p. 109.
PropertyError Device::write(uint16_t objectType, uint8_t pid, uint8_t count, uint16_t start, const uint8_t *data, size_t length)
{
    Value value;
    if (!find(objectType, pid, value)) return PropertyError::Void;
    if (count == 0 || (size_t)start + count - 1 > value._count) return PropertyError::IndexRange;
    if (!value._writable || start == 0) return PropertyError::ReadOnly;
    if (length != (size_t)count * value._size) return PropertyError::TypeConflict;

    if (objectType == OBJECT_KNXNETIP) // PID 52, the only writable property of the object, two octets
    {
        setAddress((uint16_t)((data[0] << 8) | data[1]));
        return PropertyError::None;
    }

    uint8_t octet = data[0]; // all other writable properties have exactly one octet
    if (pid == PID_SUBNET_ADDR)
        setAddress((uint16_t)((octet << 8) | (_address & 0x00FF)));
    else if (pid == PID_DEVICE_ADDR)
        setAddress((uint16_t)((_address & 0xFF00) | octet));
    else if (objectType == OBJECT_DEVICE)
    {
        if (octet > 1) return PropertyError::OutOfRange; // bits 1-7 are always 0 (03_05_01 §4.3.5)
        _programmingMode = octet != 0;
    }
    else
    {
        // Known but not supported (raw, transport layer): "illegal command" (09_03 §3.5.4.2.2 p. 36).
        if (octet == 0x02 || octet == 0x06) return PropertyError::IllegalCommand;
        if (octet != COMM_MODE_LINK && octet != COMM_MODE_BUSMONITOR && octet != COMM_MODE_NONE) return PropertyError::OutOfRange;
        _commMode = octet;
    }
    return PropertyError::None;
}

} // namespace TPUsb
