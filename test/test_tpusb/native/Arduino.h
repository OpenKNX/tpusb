#pragma once

// Arduino replacement for the PC: only millis() and micros() are needed. In the tests the clock is set by hand,
// the host program takes the real time (TPUSB_REAL_CLOCK).
#include <stddef.h>
#include <stdint.h>

#ifdef TPUSB_REAL_CLOCK

    #include <chrono>

inline uint64_t nativeClockUs()
{
    static const auto start = std::chrono::steady_clock::now();
    return (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();
}

#else

inline uint64_t &nativeClockUs()
{
    static uint64_t now = 0;
    return now;
}

#endif

inline uint32_t micros()
{
    return (uint32_t)nativeClockUs();
}

inline uint32_t millis()
{
    return (uint32_t)(nativeClockUs() / 1000);
}
