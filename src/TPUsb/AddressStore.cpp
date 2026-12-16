#include "TPUsb/AddressStore.h"

#include <Arduino.h>
#include <string.h>

namespace TPUsb
{

namespace
{

// File: identifier, address (2), mode, check octet. The check octet catches a half-written or foreign file, even if
// the file system considers it intact.
constexpr uint8_t MAGIC[4] = {'t', 'p', 's', '1'};
constexpr size_t FILE_SIZE = 8;

uint8_t check(uint8_t high, uint8_t low, uint8_t mode)
{
    return (uint8_t)(high ^ low ^ mode ^ 0x5A);
}

// Old sector (versions before the file system): pages with identifier "tpu1", address, address inverted; the last valid one applies.
constexpr uint8_t LEGACY_MAGIC[4] = {'t', 'p', 'u', '1'};
constexpr size_t LEGACY_RECORD = 8;
constexpr size_t LEGACY_PAGES = FlashSector::SIZE / FlashSector::PAGE;

} // namespace

bool AddressStore::legacyAddress(uint16_t &address) const
{
    if (_legacy == nullptr) return false;
    bool found = false;
    for (size_t i = 0; i < LEGACY_PAGES; i++)
    {
        const uint8_t *page = _legacy->data() + i * FlashSector::PAGE;
        uint16_t value = (uint16_t)((page[4] << 8) | page[5]);
        uint16_t inverted = (uint16_t)((page[6] << 8) | page[7]);
        if (memcmp(page, LEGACY_MAGIC, sizeof(LEGACY_MAGIC)) != 0 || (uint16_t)~value != inverted) continue;
        address = value;
        found = true;
    }
    return found;
}

uint16_t AddressStore::load(uint16_t fallback)
{
    _stored = fallback;
    _storedMode = UsbMode::Hid;
    _migrate = false;

    uint8_t data[SettingsFile::MAX];
    size_t length = 0;
    switch (_file.read(data, sizeof(data), length))
    {
        case SettingsFile::Read::Ok:
            if (length == FILE_SIZE && memcmp(data, MAGIC, sizeof(MAGIC)) == 0 && data[7] == check(data[4], data[5], data[6]) && data[6] <= (uint8_t)UsbMode::Network)
            {
                _stored = (uint16_t)((data[4] << 8) | data[5]);
                _storedMode = (UsbMode)data[6];
                _result = LoadResult::File;
            }
            else
                _result = LoadResult::Unreadable;
            break;
        case SettingsFile::Read::Missing:
            // First start with file system: adopt the address from the old sector, once.
            if (legacyAddress(_stored))
            {
                _migrate = true;
                _result = LoadResult::Migrated;
            }
            else
                _result = LoadResult::Defaults;
            break;
        case SettingsFile::Read::Unreadable:
            _result = LoadResult::Unreadable;
            break;
        case SettingsFile::Read::Unavailable:
            _result = LoadResult::Unavailable;
            break;
    }
    _wanted = _stored;
    _wantedMode = _storedMode;
    _pending = false;
    if (_migrate)
    {
        _stored = (uint16_t)~_wanted; // not yet in the file
        changed();
    }
    return _wanted;
}

void AddressStore::save(uint16_t address)
{
    _wanted = address;
    changed();
}

void AddressStore::saveMode(UsbMode mode)
{
    _wantedMode = mode;
    changed();
}

void AddressStore::changed()
{
    _changedAt = millis();
    if (!_pending) _pendingSince = _changedAt;
    _pending = _wanted != _stored || _wantedMode != _storedMode;
}

void AddressStore::loop(bool quiet)
{
    if (!_pending) return;

    uint32_t now = millis();
    if ((quiet && now - _changedAt >= SETTLE_MS) || now - _pendingSince >= DEADLINE_MS) write();
}

void AddressStore::flush()
{
    if (_pending) write();
}

// If writing fails (no file system, full), it is not retried on every pass: the next change
// tries again. The values apply until the restart anyway.
void AddressStore::write()
{
    uint8_t data[FILE_SIZE];
    memcpy(data, MAGIC, sizeof(MAGIC));
    data[4] = (uint8_t)(_wanted >> 8);
    data[5] = (uint8_t)_wanted;
    data[6] = (uint8_t)_wantedMode;
    data[7] = check(data[4], data[5], data[6]);
    if (_file.write(data, sizeof(data)))
    {
        _stored = _wanted;
        _storedMode = _wantedMode;
        _migrate = false;
    }
    else
        _failures++;
    _pending = false;
}

} // namespace TPUsb
