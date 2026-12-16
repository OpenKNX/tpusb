#pragma once
#include <stddef.h>
#include <stdint.h>

namespace TPUsb
{
namespace Network
{

// The ring of the frames from the computer (USB network card) and the rules for the callback of the NCM class, without hardware.
// Written from the TinyUSB callback (interrupt or under __usb_mutex in the main context, never both at once),
// read only in the main context: one writer, one reader.
//
// On each call of tud_network_recv_renew() the NCM class passes on only ONE datagram of an NTB and holds back the rest
// until someone calls it again. With only one receive buffer (CFG_TUD_NCM_OUT_NTB_N = 1) reception then stands
// still forever. Therefore receive() calls renew() itself after every accepted or swallowed frame; the library catches
// the nested call and empties the NTB in one go (tinyusb issue 2711). With a full ring it does not call it
// (endless loop) and reports false; then resumeNeeded() makes up for the continued reading as soon as there is room again.
class NetRing
{
  public:
    static constexpr uint32_t FRAMES = 8;
    static constexpr size_t FRAME_MAX = 600; // like NetStack::FRAME_MAX; larger frames are none of the IP part's business

  private:
    struct Frame
    {
        uint16_t _length;
        uint8_t _data[FRAME_MAX];
    };

    Frame _frames[FRAMES];
    volatile uint32_t _head = 0;
    volatile uint32_t _tail = 0;
    volatile uint32_t _swallowed = 0;
    volatile uint32_t _stalls = 0;
    volatile bool _stalled = false; // the ring was full, the class holds back a frame

  public:
    // Callback tud_network_recv_cb(): renew is tud_network_recv_renew. true: the frame has been dealt with.
    bool receive(const uint8_t *data, uint16_t size, void (*renew)());

    // Main context: is there room again after a full ring? Then the class has to be kicked once more (call renew under the USB lock);
    // the caller does this exactly when true is returned.
    bool resumeNeeded();

    const uint8_t *front(size_t &length) const;
    void pop();

    uint32_t swallowed() const { return _swallowed; } // frames that were too large
    uint32_t stalls() const { return _stalls; }       // callbacks that reported false because of the full ring
};

} // namespace Network
} // namespace TPUsb
