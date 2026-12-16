#pragma once
#include <stddef.h>
#include <stdint.h>

#include "TPUsb/Cemi.h"
#include "TPUsb/Device.h"
#include "TPUsb/Trace.h"

namespace TPUsb
{

// Path of the replies: back onto the bus or, if the request came from the own computer, to it.
class ManagementOutput
{
  public:
    virtual ~ManagementOutput() = default;
    virtual void respond(const uint8_t *tp, size_t length, bool toHost) = 0;
};

// The smallest management part with which the physical address can be assigned: the services
// NM_IndividualAddress_Write and NM_IndividualAddress_SerialNumber_Write (03_05_02 v02.01.02 §2.3 p. 13, §2.5 p. 16),
// plus A_PropertyValue_Read/Write on the device object. No device model, no tables, no application.
//
// Connection-oriented according to transport layer style 3 (03_03_04 v01.02.03 §5.4.3 p. 24). The style is not
// arbitrary here: the computer uses the same address for ITS connections to other devices. Without an own
// connection this part must therefore stay silent (style 1 would answer with T_Disconnect and tear them down).
class Management
{
  private:
    static constexpr uint32_t CONNECTION_MS = 6000;  // connection_timeout_timer (§5 p. 17)
    static constexpr uint32_t ACKNOWLEDGE_MS = 3000; // acknowledgment_timeout_timer
    static constexpr uint8_t REPEAT_MAX = 3;         // max_rep_count
    static constexpr size_t TPDU_MAX = 16;           // all replies fit into a standard frame

    struct Peer
    {
        uint16_t _address;
        bool _host; // the own computer; its telegrams carry our own address
    };

    Device &_device;
    Trace &_trace;
    ManagementOutput &_output;

    bool _open = false;
    Peer _peer = {};
    uint8_t _receiveSequence = 0;
    uint8_t _sendSequence = 0;
    uint32_t _activeAt = 0;

    bool _waiting = false; // for T_ACK (OPEN_WAIT)
    uint32_t _sentAt = 0;
    uint8_t _repeats = 0;
    uint8_t _sentData[TPDU_MAX];
    uint8_t _sentSize = 0;
    uint8_t _sentPriority = 0;

    // The computer is recognised by _host; its address is ours and can change during the connection.
    bool isPeer(const Peer &peer) const
    {
        return _open && peer._host == _peer._host && (peer._host || peer._address == _peer._address);
    }

    void send(const Peer &peer, bool broadcast, uint8_t priority, const uint8_t *tpdu, size_t size);
    void sendControl(const Peer &peer, uint8_t tpci);
    void answer(const Peer &peer, bool connected, uint8_t priority, uint8_t *tpdu, size_t size);
    void transmitConnected();
    void disconnect();

    bool receiveBroadcast(const TpFields &fields, const Peer &peer);
    bool receiveIndividual(const TpFields &fields, const Peer &peer);
    bool application(const TpFields &fields, const Peer &peer, bool connected);

  public:
    Management(Device &device, Trace &trace, ManagementOutput &output) : _device(device), _trace(trace), _output(output) {}

    // Broadcast that this device currently accepts (programming mode or own serial number).
    bool accepts(const TpFields &fields) const;

    // Telegram to the own address or broadcast. true: processed here.
    bool receive(const uint8_t *tp, bool fromHost);

    void loop();
    void close() { _open = false; }
    bool open() const { return _open; }
};

} // namespace TPUsb
