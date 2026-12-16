#include "TPUsb/TpLink.h"

#include <Arduino.h>
#include <new>
#include <string.h>

namespace TPUsb
{

namespace
{

// One character: 13 bit times of 104 µs from start to start (03_02_02 v01.03.03 §1.4).
constexpr uint32_t CHARACTER_US = 1354;

// From the end of the last telegram octet to the end of the acknowledgement: 15 bit times of pause and one character (§2.2.7).
constexpr uint32_t ACKNOWLEDGE_US = 2708;

// This long the library waits for an acknowledgement before it delivers the telegram without one.
constexpr uint32_t NO_ACKNOWLEDGE_US = TPUART_FRAME_ACK_US;

} // namespace

TpLink::TpLink(TPUart::Interface::Abstract &interface, Device &device, Trace &trace, Options options)
    : _interface(interface), _device(device), _trace(trace), _options(options)
{
}

TpLink::~TpLink()
{
    if (_dll == nullptr) return;
    _dll->end();
    _dll->~DataLinkLayer();
}

void TpLink::begin(TpListener &listener)
{
    _listener = &listener;
    create();
}

// The chip normally gets no address: with an address set it acknowledges EVERY
// group telegram on its own (NCN5130 p. 36, "... or whose destination address is the group address"). Therefore the
// callback acknowledges, and the address goes into the chip only with TPUSB_ACK_GROUPS.
void TpLink::create()
{
    _dll = new (_storage) TPUart::DataLinkLayer(_interface);
    _dll->registerFrameCallback([this](TPUart::Frame &frame) { onFrame(frame); });
    _dll->registerMessage([this](const char *message, bool) { _trace.event("TPUART: %s", message); });
    _chipAddress = 0;
    _dll->registerCheckAcknowledge([this](uint16_t destination, bool group) { return acknowledge(destination, group); });
    _dll->begin(TPUart::BcuType::Ncn5120);
}

void TpLink::restart()
{
    _count = 0;
    _sending = false;
    _dll->end();
    _dll->~DataLinkLayer();
    create();
}

void TpLink::drop()
{
    if (_sending)
        restart();
    else
        _count = 0;
}

// From the tick. Own address and broadcast count as addressed (03_02_02 §2.4.2 p. 38, cases 1.1 and 4).
TPUart::AckType TpLink::acknowledge(uint16_t destination, bool group) const
{
    bool addressed = group ? (destination == 0 || _options._ackGroups) : destination == _device.address();
    return addressed ? TPUart::AckType::Addressed : TPUart::AckType::None;
}

bool TpLink::connected() const
{
    TPUart::BcuState state = _dll->bcuState();
    if (state != TPUart::BcuState::Connected && state != TPUart::BcuState::BusMonitor) return false;

    // The chip also answers without a bus if it is supplied otherwise; its own report then takes precedence.
    TPUart::SystemState &system = _dll->getSystemState();
    return state == TPUart::BcuState::BusMonitor || !system.isValid() || system.vbus();
}

bool TpLink::send(const uint8_t *tp, size_t length, bool fromHost)
{
    if (_count == JOBS || length > TP_FRAME_MAX) return false;
    if (_count == 0) _progressAt = millis();

    Job &job = _jobs[(_head + _count++) % JOBS];
    job._length = (uint16_t)length;
    job._fromHost = fromHost;
    memcpy(job._data, tp, length);
    return true;
}

// The only place in the project that calls pushTransmitQueue().
TpLink::HandOver TpLink::handOver(const Job &job)
{
    if (_monitor || !connected() || _dll->isBusMonitor()) return HandOver::Wait;
    return _dll->pushTransmitQueue(job._data, job._length) ? HandOver::Sent : HandOver::Rejected;
}

void TpLink::finishJob(bool positive)
{
    Job job = _jobs[_head]; // copy: the callback may queue new orders
    _head = (_head + 1) % JOBS;
    _count--;
    _sending = false;
    _progressAt = millis();
    _listener->telegramConfirmed(job._data, job._length, job._fromHost, positive);
}

void TpLink::runJobs()
{
    if (_count == 0) return;

    if (!_sending)
    {
        switch (handOver(_jobs[_head]))
        {
            case HandOver::Rejected:
                finishJob(false);
                return;
            case HandOver::Sent:
                _sending = true;
                _idle = false;
                _telegrams++;
                return;
            case HandOver::Wait:
                break;
        }
    }
    else
    {
        // ASSUMPTION: if the confirmation of the chip comes too late, the library discards it. Whether the telegram arrived is
        // then open and is reported as an error.
        bool idle = _dll->getTransmitter().state() == TPUart::TxState::Idle && _dll->getTransmitter().queueUsed() == 0;
        if (!idle)
            _idle = false;
        else if (!_idle)
        {
            _idle = true;
            _idleSince = millis();
        }
        else if (millis() - _idleSince >= UNCONFIRMED_MS)
        {
            finishJob(false);
            return;
        }
    }

    // Bus gone or permanently faulty: no confirmation (03_06_03 §4.1.5.2.2 p. 75), and nothing is resent.
    if (millis() - _progressAt >= STALL_MS)
    {
        _trace.event("bus disturbed, %u telegrams discarded", (unsigned)_count);
        drop();
    }
}

void TpLink::switchMode()
{
    if (!_dll->isConnected() || _monitor == _dll->isBusMonitor()) return;
    if (millis() - _modeRequestedAt < MODE_SWITCH_MS) return;

    _modeRequestedAt = millis();
    if (_monitor)
    {
        drop();
        _dll->startMonitoring(); // false during chip detection, then next time
    }
    else
        _dll->reset();
}

void TpLink::loop()
{
    _dll->loop();
    if (_dll->queueOverflow() || _dll->interfaceOverflow())
    {
        _monitorLost = true;
        _trace.event("TPUART receive overflow");
    }

    if (_options._ackGroups && _chipAddress != _device.address())
        if (_dll->setOwnAddress(_device.address())) _chipAddress = _device.address();

    switchMode();
    runJobs();
}

void TpLink::onFrame(TPUart::Frame &frame)
{
    if (_dll->isBusMonitor())
    {
        onMonitorFrame(frame);
        return;
    }

    if (frame.isTransmitted())
    {
        // Repetitions of the own telegram come without DATA_CON, only the last echo carries the result.
        if (frame.isDataCon() && _sending) finishJob(!frame.isNack());
        return;
    }
    if (!frame.isValid() || frame.isFiltered() || !frame.isFrame()) return;

    _telegrams++;
    _listener->telegramReceived(frame.buffer(), frame.length());
}

// The library delivers telegram and acknowledgement together and without time. The time is calculated back
// (ASSUMPTION: octets without gaps), accurate to about 1 ms. Required is the end of the control byte (03_06_03 p. 98).
void TpLink::onMonitorFrame(TPUart::Frame &frame)
{
    uint32_t now = micros();
    size_t length = frame.length();
    if (length == 0) return;

    _telegrams++;
    uint32_t end = now - (frame.isAck() ? ACKNOWLEDGE_US : NO_ACKNOWLEDGE_US);
    _listener->monitorReceived(frame.buffer(), length, end - (uint32_t)(length - 1) * CHARACTER_US, frame.isInvalid(), _monitorLost);
    _monitorLost = false;

    if (!frame.isAck()) return;
    uint8_t acknowledge = 0xCC; // codes from 03_02_02 Figure 37
    if (frame.isNack()) acknowledge &= 0x0C;
    if (frame.isBusy()) acknowledge &= 0xC0;
    _listener->monitorReceived(&acknowledge, 1, now, false, false);
}

} // namespace TPUsb
