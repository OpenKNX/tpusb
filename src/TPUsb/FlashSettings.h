#pragma once
#ifdef ARDUINO_ARCH_RP2040

#include "TPUsb/AddressStore.h"

namespace TPUsb
{

// The settings (address, USB mode) as one file in a small LittleFS in the flash of the device (size:
// board_build.filesystem_size in platformio.ini). The file system is mounted only at first access, which is in
// Device::begin() in setup(), thus before the watchdog: a first formatting takes about one second.
//
// - cannot be mounted (empty flash, remains of a foreign firmware): format
// - mounted: only the own file is touched, foreign files remain
// - writing: into a new file, then rename; an aborted file leaves the old one valid
class LittleFsSettings : public SettingsFile
{
  private:
    enum class State : uint8_t
    {
        Unknown,
        Mounted,
        Failed,
    };

    State _state = State::Unknown;
    bool mount();

  public:
    Read read(uint8_t *data, size_t capacity, size_t &length) override;
    bool write(const uint8_t *data, size_t length) override;
};

} // namespace TPUsb

#endif // ARDUINO_ARCH_RP2040
