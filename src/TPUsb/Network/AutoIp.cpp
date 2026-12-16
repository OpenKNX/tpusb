#include "TPUsb/Network/AutoIp.h"

namespace TPUsb
{
namespace Network
{

// xorshift32: no cryptography, only different values for different devices
uint32_t AutoIp::next()
{
    _random ^= _random << 13;
    _random ^= _random >> 17;
    _random ^= _random << 5;
    return _random;
}

void AutoIp::start(const uint8_t *mac, uint32_t now)
{
    _random = 2166136261u; // FNV-1a over the Ethernet address
    for (size_t i = 0; i < 6; i++)
        _random = (_random ^ mac[i]) * 16777619u;
    if (_random == 0) _random = 1;

    _conflicts = 0;
    probe(now);
}

void AutoIp::probe(uint32_t now)
{
    _candidate = FIRST + next() % COUNT;
    _state = State::Probing;
    _sent = 0;
    _defended = false;
    _since = now;
    _delay = _conflicts >= MAX_CONFLICTS ? RATE_LIMIT_INTERVAL_MS : between(0, PROBE_WAIT_MS);
}

void AutoIp::conflict(uint32_t now)
{
    if (_conflicts < MAX_CONFLICTS) _conflicts++;
    probe(now);
}

AutoIp::Action AutoIp::loop(uint32_t now, bool sent)
{
    switch (_state)
    {
        case State::Stopped:
            break;

        case State::Probing:
            if (!sent)
            {
                _since = now;
                break;
            }
            if (now - _since < _delay) break;
            _since = now;
            if (_sent < PROBE_NUM)
            {
                _sent++;
                _delay = _sent < PROBE_NUM ? between(PROBE_MIN_MS, PROBE_MAX_MS) : ANNOUNCE_WAIT_MS;
                return Action::Probe;
            }
            _state = State::Claimed;
            _sent = 1;
            return Action::Announce;

        case State::Claimed:
            if (_sent >= ANNOUNCE_NUM || now - _since < ANNOUNCE_INTERVAL_MS) break;
            _since = now;
            _sent++;
            return Action::Announce;
    }
    return Action::None;
}

AutoIp::Action AutoIp::arpReceived(uint32_t sender, uint32_t target, bool request, uint32_t now)
{
    if (_state == State::Probing)
    {
        // Somebody has the address, or is probing for the same one right now.
        if (sender == _candidate || (request && sender == 0 && target == _candidate)) conflict(now);
        return Action::None;
    }
    if (_state != State::Claimed || sender != _candidate) return Action::None;

    // Defend it once; if the other one insists within DEFEND_INTERVAL, give it up (§2.5 b).
    if (_defended && now - _defendedAt < DEFEND_INTERVAL_MS)
    {
        conflict(now);
        return Action::None;
    }
    _defended = true;
    _defendedAt = now;
    return Action::Announce;
}

} // namespace Network
} // namespace TPUsb
