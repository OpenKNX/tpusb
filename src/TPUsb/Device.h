#pragma once
#include <stddef.h>
#include <stdint.h>

#include "TPUsb/AddressStore.h"
#include "TPUsb/Config.h"
#include "TPUsb/DeviceIdentity.h"

namespace TPUsb
{

// Values of PID_COMM_MODE (03_06_03 v01.04.02 Table 17 p. 116).
constexpr uint8_t COMM_MODE_LINK = 0x00;
constexpr uint8_t COMM_MODE_BUSMONITOR = 0x01;
constexpr uint8_t COMM_MODE_NONE = 0xFF;

constexpr uint16_t OBJECT_DEVICE = 0;
constexpr uint16_t OBJECT_CEMI_SERVER = 8;
constexpr uint16_t OBJECT_KNXNETIP = 11; // KNXnet/IP Parameter Object (03_05_01 v01.10.01 §4.9 p. 144), network mode only

// How the device gets its IP address (03_08_03 v01.07.03 §2.5.5 to §2.5.7 p. 10-11): AutoIP only.
constexpr uint8_t IP_ASSIGNMENT_AUTOIP = 0x08;
constexpr uint8_t IP_CAPABILITY_AUTOIP = 0x04;

// What the KNXnet/IP parameter object reports about the network. Set only in network mode; without it the object does not
// exist, and in HID mode everything stays as before.
struct NetworkInfo
{
    uint32_t _address; // IPv4, most significant octet first; 0: none yet
    uint32_t _mask;
    uint8_t _mac[6];
    const char *_name; // device friendly name, at most 30 characters
};

// Error codes of the property services (03_06_03 §4.1.7.3.7 p. 109).
enum class PropertyError : uint8_t
{
    None = 0xFF,
    OutOfRange = 0x01,
    ReadOnly = 0x05,
    IllegalCommand = 0x06,
    Void = 0x07,
    TypeConflict = 0x08,
    IndexRange = 0x09,
};

// What the device knows about itself: address, programming mode, operating mode, properties of the device object and of the
// cEMI server object. Address and programming mode are changed by the computer, the bus and the button - always through here.
class Device
{
  public:
    static constexpr size_t SERIAL_SIZE = 6;
    static constexpr size_t VALUE_MAX = 30; // the display name in the KNXnet/IP object

  private:
    struct Value
    {
        uint8_t _data[VALUE_MAX];
        uint8_t _size;  // octets per element
        uint8_t _count; // elements
        bool _writable;
    };

    AddressStore _store;
    volatile uint16_t _address = 0; // also read by the tick for the acknowledgement
    uint16_t _manufacturer = 0;
    uint8_t _serial[SERIAL_SIZE] = {};
    bool _programmingMode = false;
    uint8_t _commMode = COMM_MODE_LINK;
    bool _mediumAvailable = false;
    const NetworkInfo *_network = nullptr;

    bool find(uint16_t objectType, uint8_t pid, Value &value) const;

  public:
    explicit Device(SettingsFile &file, const FlashSector *legacy = nullptr) : _store(file, legacy) {}

    // chipId: four octets, make the serial number unique.
    void begin(const DeviceIdentity &identity, const uint8_t *chipId);

    uint16_t address() const { return _address; }
    void setAddress(uint16_t address);

    uint16_t manufacturer() const { return _manufacturer; }
    const uint8_t *serial() const { return _serial; }

    bool programmingMode() const { return _programmingMode; }
    void setProgrammingMode(bool on) { _programmingMode = on; }

    uint8_t commMode() const { return _commMode; }
    void setCommMode(uint8_t mode) { _commMode = mode; }

    void setMediumAvailable(bool available) { _mediumAvailable = available; }
    bool mediumAvailable() const { return _mediumAvailable; }

    AddressStore &store() { return _store; }

    // What the device reports itself as on USB; applies from the next start.
    UsbMode mode() const { return _store.mode(); }
    void setMode(UsbMode mode) { _store.saveMode(mode); }

    // In network mode: the KNXnet/IP parameter object and the APDU lengths of the interface are present.
    void setNetwork(const NetworkInfo *network) { _network = network; }
    const NetworkInfo *network() const { return _network; }

    // start 0 reads the number of elements. out holds VALUE_MAX octets.
    PropertyError read(uint16_t objectType, uint8_t pid, uint8_t count, uint16_t start, uint8_t *out, size_t &length) const;
    PropertyError write(uint16_t objectType, uint8_t pid, uint8_t count, uint16_t start, const uint8_t *data, size_t length);
};

} // namespace TPUsb
