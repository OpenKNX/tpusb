#pragma once
#include <stddef.h>
#include <stdint.h>

#include "TPUsb/Config.h"

namespace TPUsb
{

// Trace for the serial console. Recording is binary into a fixed ring, output is only what
// the console currently takes - HID and TPUART never wait for it. If the ring is full, the oldest entry drops out,
// and the next line states the number. Everything in the main context.
//
// Lines (µs since start, continuous):
//   <µs> H>D [64] 01 13 09 ...     report from the computer; trailing zeros are omitted, the length in brackets
//   <µs> D>H [64] 01 13 0A ...     report to the computer
//   <µs> # text                    event
//   <µs> # lost <n>                n entries are missing before it
class Trace
{
  public:
    enum class Kind : uint8_t
    {
        FromHost,
        ToHost,
        Event,
    };

    static constexpr size_t LINE_SIZE = 40 + 64 * 3 + 2;

  private:
    static constexpr size_t CAPACITY = TPUSB_TRACE ? 160 : 1;
    static constexpr size_t DATA_MAX = 64;

    struct Entry
    {
        uint32_t _us;
        Kind _kind;
        uint16_t _length; // full length, _stored of it are stored
        uint8_t _stored;
        uint8_t _data[DATA_MAX];
    };

    Entry _entries[CAPACITY];
    size_t _head = 0;
    size_t _count = 0;
    uint32_t _lost = 0;
    uint64_t _now = 0; // 64-bit time of the last output, the 32 bits of micros() overflow after 71 minutes

    void add(Kind kind, uint32_t us, const uint8_t *data, size_t length);
    uint64_t extend(uint32_t us);

  public:
    void report(bool fromHost, uint32_t us, const uint8_t *report);
    void event(const char *format, ...) __attribute__((format(printf, 2, 3)));

    // Next line including line end; line holds LINE_SIZE characters. 0: nothing there.
    size_t nextLine(char *line);
};

} // namespace TPUsb
