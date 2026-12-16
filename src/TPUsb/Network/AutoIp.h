#pragma once
#include <stddef.h>
#include <stdint.h>

#include "TPUsb/Network/Net.h"

namespace TPUsb
{
namespace Network
{

// The own IPv4 address by AutoIP (RFC 3927, 03_08_02 v01.06.02 Core §8.5.1.3 p. 47): chosen from 169.254.1.0 to 169.254.254.255,
// probed by ARP, announced, defended - and given up if another host insists on it. Only the decisions are made here; NetStack
// builds and sends the ARP packets. Nothing waits.
class AutoIp
{
  public:
    static constexpr uint32_t MASK = ipv4(255, 255, 0, 0);
    static constexpr uint32_t FIRST = ipv4(169, 254, 1, 0); // the first and the last 256 addresses are reserved (§2.1)
    static constexpr uint32_t COUNT = 254 * 256;

    // RFC 3927 §9
    static constexpr uint32_t PROBE_WAIT_MS = 1000;
    static constexpr uint8_t PROBE_NUM = 3;
    static constexpr uint32_t PROBE_MIN_MS = 1000;
    static constexpr uint32_t PROBE_MAX_MS = 2000;
    static constexpr uint32_t ANNOUNCE_WAIT_MS = 2000;
    static constexpr uint8_t ANNOUNCE_NUM = 2;
    static constexpr uint32_t ANNOUNCE_INTERVAL_MS = 2000;
    static constexpr uint8_t MAX_CONFLICTS = 10;
    static constexpr uint32_t RATE_LIMIT_INTERVAL_MS = 60000;
    static constexpr uint32_t DEFEND_INTERVAL_MS = 10000;

    // The ARP packet to send now: a probe asks for candidate() without naming a sender, an announcement names it.
    enum class Action : uint8_t
    {
        None,
        Probe,
        Announce,
    };

  private:
    enum class State : uint8_t
    {
        Stopped, // no link
        Probing,
        Claimed,
    };

    State _state = State::Stopped;
    uint32_t _random = 1;
    uint32_t _candidate = 0;
    uint32_t _since = 0; // last step
    uint32_t _delay = 0; // until the next one
    uint8_t _sent = 0;   // probes, then announcements
    uint8_t _conflicts = 0;
    bool _defended = false;
    uint32_t _defendedAt = 0;

    uint32_t next();
    uint32_t between(uint32_t low, uint32_t high) { return low + next() % (high - low + 1); }
    void probe(uint32_t now);
    void conflict(uint32_t now);

  public:
    // The link is there: begin anew. The same Ethernet address always tries the same addresses in the same order (§2.1), so
    // the device normally keeps its address.
    void start(const uint8_t *mac, uint32_t now);
    void stop() { _state = State::Stopped; }

    uint32_t address() const { return _state == State::Claimed ? _candidate : 0; } // 0: none (yet)
    uint32_t candidate() const { return _candidate; }

    // sent: everything handed over so far has left the device. A probe that is still waiting for the computer does not count.
    Action loop(uint32_t now, bool sent);

    // An ARP packet from another host, request or reply (§2.2.1, §2.5).
    Action arpReceived(uint32_t sender, uint32_t target, bool request, uint32_t now);
};

} // namespace Network
} // namespace TPUsb
