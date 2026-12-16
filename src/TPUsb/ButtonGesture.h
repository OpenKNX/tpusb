#pragma once
#include <stdint.h>

namespace TPUsb
{

// What the button does with the duration of the press. Without hardware so that the deadlines can be tested; main.cpp passes
// in only the state of the pin and the clock.
//
//   under 2 s, release          toggle programming mode
//   2 to 4 s, release           nothing
//   from 4 s                    the LED shows it (releaseNow()): releasing now switches the USB mode
//   4 to 10 s, release          switch USB mode, then restart
//   10 to 15 s, release         nothing
//   held 15 s                   bootloader (immediately, without releasing)
class ButtonGesture
{
  public:
    enum class Event : uint8_t
    {
        None,
        ProgrammingToggle,
        SwitchMode,
        Bootloader,
    };

    static constexpr uint32_t DEBOUNCE_MS = 30;
    static constexpr uint32_t SHORT_PRESS_MS = 2000;
    static constexpr uint32_t SWITCH_FROM_MS = 4000;
    static constexpr uint32_t SWITCH_UNTIL_MS = 10000;
    static constexpr uint32_t BOOTLOADER_MS = 15000;

  private:
    bool _pressed = false;
    uint32_t _changedAt = 0;

  public:
    // On every pass of the main loop.
    Event update(bool pressed, uint32_t now)
    {
        uint32_t held = now - _changedAt;
        if (pressed == _pressed)
            return _pressed && held >= BOOTLOADER_MS ? Event::Bootloader : Event::None;
        if (held < DEBOUNCE_MS) return Event::None;

        _pressed = pressed;
        _changedAt = now;
        if (pressed) return Event::None;
        if (held < SHORT_PRESS_MS) return Event::ProgrammingToggle;
        if (held >= SWITCH_FROM_MS && held < SWITCH_UNTIL_MS) return Event::SwitchMode;
        return Event::None;
    }

    // Pressed and within the window in which releasing switches the USB mode: the LED should show it.
    bool releaseNow(uint32_t now) const
    {
        uint32_t held = now - _changedAt;
        return _pressed && held >= SWITCH_FROM_MS && held < SWITCH_UNTIL_MS;
    }
};

} // namespace TPUsb
