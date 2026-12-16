#pragma once
#include <stddef.h>
#include <stdint.h>

#include "TPUsb/Config.h"
#include "TPUsb/Device.h"
#include "TPUart/DataLinkLayer.h"
#include "TPUsb/Trace.h"

namespace TPUsb
{

// What comes from the bus. All calls from TpLink::loop(), partly from within the library: never call drop() or
// restart() in them, send() is allowed.
class TpListener
{
  public:
    virtual ~TpListener() = default;

    // Valid telegram of another participant including check octet, repetitions already sorted out.
    virtual void telegramReceived(const uint8_t *tp, size_t length) = 0;

    // Result of an order from send(). With a faulty bus it does not come (03_06_03 §4.1.5.2.2 p. 75).
    virtual void telegramConfirmed(const uint8_t *tp, size_t length, bool fromHost, bool positive) = 0;

    // Bus monitor: telegram or acknowledgement (1 octet). at: micros() at the end of the first octet.
    virtual void monitorReceived(const uint8_t *data, size_t length, uint32_t at, bool error, bool lost) = 0;
};

// Connection to the TPUART. Only one telegram at a time is passed to the library, so every confirmation
// belongs unambiguously to its order.
class TpLink
{
  public:
    struct Options
    {
        bool _ackGroups;
    };

  private:
    static constexpr size_t JOBS = 12;
    static constexpr uint32_t STALL_MS = 3000;        // recommended waiting time of the client (03_06_03 §4.1.5.1 p. 74)
    static constexpr uint32_t UNCONFIRMED_MS = 50;    // transmit path free, but no confirmation arrived
    static constexpr uint32_t MODE_SWITCH_MS = 50;

    struct Job
    {
        uint16_t _length;
        bool _fromHost;
        uint8_t _data[TP_FRAME_MAX];
    };

    enum class HandOver : uint8_t
    {
        Wait,
        Rejected,
        Sent,
    };

    TPUart::Interface::Abstract &_interface;
    Device &_device;
    Trace &_trace;
    Options _options;
    TpListener *_listener = nullptr;

    // Recreated in place (restart()): only this way does the library forget a telegram that it would otherwise still send after
    // the bus comes back.
    alignas(TPUart::DataLinkLayer) uint8_t _storage[sizeof(TPUart::DataLinkLayer)];
    TPUart::DataLinkLayer *_dll = nullptr;
    uint16_t _chipAddress = 0;

    Job _jobs[JOBS];
    size_t _head = 0;
    size_t _count = 0;
    bool _sending = false;       // the foremost order is with the library
    uint32_t _progressAt = 0;
    uint32_t _idleSince = 0;
    bool _idle = false;

    bool _monitor = false;
    bool _monitorLost = false;
    uint32_t _modeRequestedAt = 0;
    uint32_t _telegrams = 0;

    void create();
    HandOver handOver(const Job &job);
    void runJobs();
    void finishJob(bool positive);
    void switchMode();
    void onFrame(TPUart::Frame &frame);
    void onMonitorFrame(TPUart::Frame &frame);
    TPUart::AckType acknowledge(uint16_t destination, bool group) const;

  public:
    TpLink(TPUart::Interface::Abstract &interface, Device &device, Trace &trace, Options options);
    ~TpLink();

    void begin(TpListener &listener);
    void loop();

    // Only where no timer ticks (tests, host program).
    void tick() { _dll->tick(); }

    // Queue an order, including check octet. false: queue full.
    bool send(const uint8_t *tp, size_t length, bool fromHost);

    // Discard all orders without confirmation; what is already at the chip is aborted with its reset.
    void drop();
    void restart();

    void setMonitor(bool on) { _monitor = on; }

    bool connected() const;
    bool quiet() const { return _count == 0; }
    uint32_t telegrams() const { return _telegrams; } // counter for the LED
    TPUart::DataLinkLayer &dataLinkLayer() { return *_dll; }
};

} // namespace TPUsb
