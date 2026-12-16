#pragma once
#include <stddef.h>
#include <stdint.h>

namespace TPUsb
{

// The old sector with the address (versions before the file system): now only read, once at the first start with
// file system. On the device the last sector (main.cpp), in the tests a buffer.
class FlashSector
{
  public:
    static constexpr size_t SIZE = 4096;
    static constexpr size_t PAGE = 256;

    virtual ~FlashSector() = default;
    virtual const uint8_t *data() const = 0;
};

// Store a small file permanently. On the device LittleFS in flash (FlashSettings.cpp), in the tests a buffer. The
// interface is narrow so that the tests run without flash.
class SettingsFile
{
  public:
    static constexpr size_t MAX = 16;

    enum class Read : uint8_t
    {
        Ok,          // read
        Missing,     // the file system is there, the file is not
        Unreadable,  // there is a file, but it cannot be read
        Unavailable, // no file system
    };

    virtual ~SettingsFile() = default;
    virtual Read read(uint8_t *data, size_t capacity, size_t &length) = 0;

    // Fail-safe: first into a new file, then rename. false: not written (the old file remains valid).
    virtual bool write(const uint8_t *data, size_t length) = 0;
};

// What the device reports itself as on USB. Stored together with the address; without an entry Hid applies.
enum class UsbMode : uint8_t
{
    Hid = 0,     // KNX USB interface (HID, cEMI)
    Network = 1, // USB network card with KNXnet/IP server
};

// Where the values come from after the start.
enum class LoadResult : uint8_t
{
    File,        // from the file
    Migrated,    // file was missing, the address was in the old sector and is adopted
    Defaults,    // file was missing, no old sector either: defaults
    Unreadable,  // the file was there but not readable: defaults, the next change replaces it
    Unavailable, // no file system: defaults, nothing is stored
};

// Permanent storage of the own physical address (required in 03_05_01 v01.10.01 §4.7.6.3.1 p. 114) and of the USB mode
// in a file of 8 octets. Written only on a change, delayed and preferably at rest: writing flash stops
// all interrupts, including the clock of the TPUART library and USB (see docs/agents/Address.md).
class AddressStore
{
  private:
    static constexpr uint32_t SETTLE_MS = 2000;    // the address comes in two writes (PID 57 and 58)
    static constexpr uint32_t DEADLINE_MS = 10000; // then also without rest

    SettingsFile &_file;
    const FlashSector *_legacy;
    uint16_t _stored = 0;
    uint16_t _wanted = 0;
    UsbMode _storedMode = UsbMode::Hid;
    UsbMode _wantedMode = UsbMode::Hid;
    LoadResult _result = LoadResult::Defaults;
    bool _migrate = false;
    bool _pending = false;
    uint32_t _changedAt = 0;
    uint32_t _pendingSince = 0;
    uint32_t _failures = 0;

    void write();
    void changed();
    bool legacyAddress(uint16_t &address) const;

  public:
    explicit AddressStore(SettingsFile &file, const FlashSector *legacy = nullptr) : _file(file), _legacy(legacy) {}

    uint16_t load(uint16_t fallback);
    LoadResult loadResult() const { return _result; }

    void save(uint16_t address);

    // The mode comes from the file with load(). Like the address it is written only at rest; flush() writes immediately.
    UsbMode mode() const { return _wantedMode; }
    void saveMode(UsbMode mode);

    void loop(bool quiet);
    void flush();
    bool pending() const { return _pending; }
    uint32_t failures() const { return _failures; } // write attempts that failed
};

} // namespace TPUsb
