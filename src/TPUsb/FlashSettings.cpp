#ifdef ARDUINO_ARCH_RP2040

#include "TPUsb/FlashSettings.h"

#include <Arduino.h>
#include <LittleFS.h>

namespace TPUsb
{

namespace
{

constexpr const char *PATH = "/tpusb.cfg";
constexpr const char *TEMPORARY = "/tpusb.new";

} // namespace

// Mounting formats if needed (LittleFSConfig with autoFormat). If it fails even then, there is no storage
// for this run.
bool LittleFsSettings::mount()
{
    if (_state == State::Unknown)
    {
        LittleFS.setConfig(LittleFSConfig(true));
        _state = LittleFS.begin() ? State::Mounted : State::Failed;
    }
    return _state == State::Mounted;
}

SettingsFile::Read LittleFsSettings::read(uint8_t *data, size_t capacity, size_t &length)
{
    length = 0;
    if (!mount()) return Read::Unavailable;
    if (!LittleFS.exists(PATH)) return Read::Missing;

    File file = LittleFS.open(PATH, "r");
    if (!file) return Read::Unreadable;
    size_t size = file.size();
    if (size > capacity || file.read(data, size) != (int)size) return Read::Unreadable;
    length = size;
    return Read::Ok;
}

// A write erases several blocks in a row (file, directory), each about 45 ms, at most 400 ms. The watchdog
// has 2 s and is fed between the steps (docs/agents/Architecture.md). The first formatting happens when mounting in
// setup(), before it is armed.
bool LittleFsSettings::write(const uint8_t *data, size_t length)
{
    if (!mount()) return false;

    LittleFS.remove(TEMPORARY); // remains of an aborted write, our own file
    rp2040.wdt_reset();
    File file = LittleFS.open(TEMPORARY, "w");
    if (!file) return false;
    size_t written = file.write(data, length);
    file.close();
    rp2040.wdt_reset();
    if (written != length)
    {
        LittleFS.remove(TEMPORARY);
        return false;
    }
    return LittleFS.rename(TEMPORARY, PATH);
}

} // namespace TPUsb

#endif // ARDUINO_ARCH_RP2040
