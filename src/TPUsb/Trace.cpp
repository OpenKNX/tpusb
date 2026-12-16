#include "TPUsb/Trace.h"

#include <Arduino.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "TPUsb/Hid/HidFrame.h"

namespace TPUsb
{

void Trace::add(Kind kind, uint32_t us, const uint8_t *data, size_t length)
{
    if (_count == CAPACITY)
    {
        _head = (_head + 1) % CAPACITY;
        _count--;
        _lost++;
    }

    Entry &entry = _entries[(_head + _count++) % CAPACITY];
    entry._us = us;
    entry._kind = kind;
    entry._length = (uint16_t)length;
    entry._stored = (uint8_t)(length < DATA_MAX ? length : DATA_MAX);
    memcpy(entry._data, data, entry._stored);
}

void Trace::report(bool fromHost, uint32_t us, const uint8_t *report)
{
    if (!TPUSB_TRACE) return;
    add(fromHost ? Kind::FromHost : Kind::ToHost, us, report, Hid::REPORT_SIZE);
}

void Trace::event(const char *format, ...)
{
    if (!TPUSB_TRACE) return;

    char text[DATA_MAX];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(text, sizeof(text), format, arguments);
    va_end(arguments);
    add(Kind::Event, micros(), reinterpret_cast<const uint8_t *>(text), strlen(text));
}

// Entries are at most minutes apart and may briefly overtake each other (H>D carries the time of reception).
uint64_t Trace::extend(uint32_t us)
{
    int32_t step = (int32_t)(us - (uint32_t)_now);
    uint64_t time = (int64_t)_now + step < 0 ? us : (uint64_t)((int64_t)_now + step);
    if (step > 0) _now = time;
    return time;
}

size_t Trace::nextLine(char *line)
{
    if (_lost > 0)
    {
        int length = snprintf(line, LINE_SIZE, "%llu # lost %lu\r\n", (unsigned long long)extend(_entries[_head]._us), (unsigned long)_lost);
        _lost = 0;
        return (size_t)length;
    }
    if (_count == 0) return 0;

    const Entry &entry = _entries[_head];
    _head = (_head + 1) % CAPACITY;
    _count--;

    unsigned long long us = extend(entry._us);
    if (entry._kind == Kind::Event)
        return (size_t)snprintf(line, LINE_SIZE, "%llu # %.*s\r\n", us, (int)entry._stored, reinterpret_cast<const char *>(entry._data));

    const char *name = entry._kind == Kind::FromHost ? "H>D" : "D>H";
    size_t used = (size_t)snprintf(line, LINE_SIZE, "%llu %s [%u]", us, name, (unsigned)entry._length);

    size_t stored = entry._stored;
    while (stored > 0 && entry._data[stored - 1] == 0)
        stored--;

    static const char digits[] = "0123456789ABCDEF";
    for (size_t i = 0; i < stored && used + 5 < LINE_SIZE; i++)
    {
        line[used++] = ' ';
        line[used++] = digits[entry._data[i] >> 4];
        line[used++] = digits[entry._data[i] & 0x0F];
    }
    line[used++] = '\r';
    line[used++] = '\n';
    return used;
}

} // namespace TPUsb
