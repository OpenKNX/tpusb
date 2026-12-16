#include "TPUsb/Network/NetRing.h"

#include <string.h>

#ifdef ARDUINO_ARCH_RP2040
    #include <Arduino.h>
    #define BARRIER() __dmb()
#else
    #define BARRIER() __sync_synchronize()
#endif

namespace TPUsb
{
namespace Network
{

bool NetRing::receive(const uint8_t *data, uint16_t size, void (*renew)())
{
    if (size > FRAME_MAX)
        _swallowed = _swallowed + 1; // swallowed, the computer does not send it again
    else if (_head - _tail >= FRAMES)
    {
        _stalled = true;
        _stalls = _stalls + 1;
        return false;
    }
    else
    {
        Frame &frame = _frames[_head % FRAMES];
        frame._length = size;
        memcpy(frame._data, data, size);
        BARRIER();
        _head = _head + 1;
    }
    renew();
    return true;
}

bool NetRing::resumeNeeded()
{
    if (!_stalled || _head - _tail >= FRAMES) return false;
    _stalled = false;
    return true;
}

const uint8_t *NetRing::front(size_t &length) const
{
    if (_tail == _head) return nullptr;
    BARRIER();
    const Frame &frame = _frames[_tail % FRAMES];
    length = frame._length;
    return frame._data;
}

void NetRing::pop()
{
    BARRIER();
    _tail = _tail + 1;
}

} // namespace Network
} // namespace TPUsb
