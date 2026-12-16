# Architecture.md - Structure and data flow

Part of `AGENTS.md`.

Purpose: overview before changing anything in the code - who calls whom, in which context, with which buffer.

```
Computer ─ USB ─ UsbPort ─ main.cpp ─ UsbServer ─ CemiServer ─ TpLink ─ tpuart ─ TPUART ─ bus
                                          │            │
                                      HidFrame     Management ─ Device ─ AddressStore ─ flash
                                      (Trace listens everywhere)
```

In network mode `IpServer` replaces `UsbServer` (the same `CemiServer`, `TpLink`, `Device` underneath):

```
Computer ─ USB-NCM ─ UsbPort ─ ring ─ main.cpp ─ NetStack ─ KnxIpServer ─ CemiServer ─ TpLink ─ tpuart ─ TPUART ─ bus
                                                    │ (ARP, ICMP echo, UDP)            │
                                                    └ AutoIp                       Management ─ Device ─ AddressStore ─ LittleFS
```

Everything except `main.cpp` and `UsbPort` works without hardware. `UsbServer` or `IpServer` is the whole device: tests and PC program pass reports or datagrams in and out, exactly like `main.cpp`. Details of network mode: [Network.md](Network.md). The memory of both servers is the same (placement in `main.cpp`): only the running mode occupies it.


## From the computer to the bus

1. TinyUSB reports a report, `UsbPort` puts it into a ring (64).
2. `UsbServer::receiveReport()` assembles reports and separates device features from cEMI.
3. `CemiServer` answers the local management itself, turns L_Data.req into a TP telegram and queues it at `TpLink` (12 orders).
4. `TpLink` gives the library only **one** telegram at a time. This way every confirmation belongs unambiguously to its order.

## From the bus to the computer

1. The library reads in its tick (timer interrupt) and decides there on the acknowledgement.
2. In `loop()` the finished telegram goes to `TpLink`, on to `CemiServer`.
3. To the own address and as broadcast it is seen first by `Management`; what is answered there does not go to the computer.
4. `UsbServer` splits the message and puts it into the output ring (96 reports).

## Contexts

Only TinyUSB (including filling the input ring, in network mode the frame ring in `tud_network_recv_cb`, which is pure copying) and the tick of the library, including the acknowledgement decision, run in the interrupt. Everything else runs in the main loop; nothing waits there. **There is no lwIP and no IP code in the interrupt:** `NetStack` and `KnxIpServer` run in the main loop, `TpLink` is called only from there. If the frame ring is full, `tud_network_recv_cb` accepts nothing more (`false`); the main loop releases reception again with `tud_network_recv_renew()` under `UsbLock`.

## No TinyUSB call without the lock

**Rule:** TinyUSB is called only in `src/TPUsb/UsbPort.cpp`, including `Serial` and simple queries, and there always under `UsbLock`.

TinyUSB processes its events in an interrupt. It skips itself only while `__usb_mutex` is taken. If the main loop calls something without this lock, it can interrupt it in the middle while it holds the inner lock of TinyUSB (`tu_edpt_claim()`, one for all endpoints). If it then needs the same one, it waits forever on the same core, and the device stops. This needs the serial interface: only it claims its endpoint from the interrupt. It occurred in bus monitor with trace after 49 s.

- `UsbLock` releases the lock and then lets TinyUSB run once right away: what arrived meanwhile has been left pending by the interrupt.
- Under the lock nothing long and nothing that waits. `Serial.write()` waits when the buffer is full, `if (Serial)` calls `yield()`; `UsbPort::print()` therefore writes only what surely fits.
- **The core also violates the rule:** after every `loop()` it calls its `yield()`, and that sends off the serial interface without the lock. `UsbPort.cpp` replaces it.
- The input ring keeps one writer and one reader: `onSetReport()` runs in the interrupt or in the main loop, but always under `__usb_mutex`, so never twice at once.

`scripts/check_usb_lock.py` aborts every build if such a call appears outside `UsbPort.cpp` or the `yield()` of the core is in the program.

## Watchdog

Second safeguard: if the main loop stands still for 2 s, the device restarts. The longest permitted pause is erasing the flash sector (usually 45 ms, at most about 400 ms). It is armed only after `setup()`. Before the bootloader it is switched off only right before the jump (nobody feeds it in the bootloader). The way over 1200 baud on the console also jumps from the main loop: the callback of TinyUSB (`--wrap=_Z21TinyUSB_Port_EnterDFUv`) only sets a flag, `enterBootloader()` stores, detaches USB, keeps feeding the watchdog for another 100 ms and then jumps. Reason: switched off and jumped in the interrupt or under `__usb_mutex`, the device hung in network mode (the lock stayed taken, the main loop waited in it, no watchdog). Observed on 2026-12-16 only with stalled reception; after its correction the old way worked on the device without a hang. The cause remains open (ASSUMPTION), the new way is a safeguard.

The first formatting of LittleFS happens in `setup()` before arming; later writes feed it between the steps (`src/TPUsb/FlashSettings.cpp`). The restart when switching the USB mode switches it off beforehand.

The trace states the reason twice: at start (`restarted by watchdog`) and once more when the console is opened for the first time. If it is there, it is always an error to be investigated. The computer sees a device unplugged and plugged in again, in operating mode 00h.

## When something is full

| Buffer | Behaviour |
|---|---|
| Input (64 reports) | new report lost, message in the trace |
| Send orders (12) | L_Data.req is confirmed negatively immediately |
| Network: input ring (8 frames) | reception is halted until the main loop has room; too large frames count as lost |
| Network: output (8 frames) | `NetStack` discards, `dropped()` counts |
| Network: 12 cEMI messages per connection | 3 only for replies and confirmations; otherwise the new one is dropped |
| Output (96 reports) | a message fits in completely or not at all; 16 slots are reserved for replies and confirmations |
| Output, nobody reads | after 1 s everything waiting is discarded, see below |
| Trace (160 entries) | the oldest drops out, the next line states the number |

**Program on the computer closed, device still in bus monitor:** The operating mode stays until someone changes it, sends M_Reset or unplugs the device. The device keeps listening and discards what has accumulated once per second (in the trace each time `host not reading`). One report is already in the USB buffer and cannot be recalled: the next program gets it first, stale. After that the lost bit shows the gap.

## Source files

Namespace and folder match, as in tpuart: the common part in `TPUsb`, what belongs to only one USB mode in `TPUsb::Hid` and `TPUsb::Network`.

| | |
|---|---|
| `src/main.cpp` | name and identifier at the top (only there, `src/TPUsb/DeviceIdentity.h`); hardware: button, LED, watchdog, main loop, choice of the USB mode |
| `src/TPUsb/UsbPort` | the only access to TinyUSB: HID, NCM network card and console |
| `src/TPUsb/Network/IpServer`, `src/TPUsb/Network/KnxIpServer` | network mode: the whole device without hardware, KNXnet/IP (search, connections, tunnel, device management) |
| `src/TPUsb/Network/NetRing` | input ring of the network card and the rules of the callback (without hardware) |
| `src/TPUsb/Network/NetStack`, `src/TPUsb/Network/AutoIp`, `src/TPUsb/Network/Net.h` | mini network: Ethernet, ARP, ICMP echo, UDP, own address |
| `src/TPUsb/ButtonGesture.h` | button sequences (programming mode, switching, bootloader) |
| `src/TPUsb/Hid/UsbServer` | device features, output to the computer; the whole device without hardware |
| `src/TPUsb/Hid/HidFrame` | split and assemble HID reports |
| `src/TPUsb/CemiServer`, `src/TPUsb/Cemi` | cEMI messages, conversion cEMI ↔ TP |
| `src/TPUsb/TpLink` | connection to tpuart, the only place that sends |
| `src/TPUsb/Management` | address assignment |
| `src/TPUsb/Device`, `src/TPUsb/AddressStore`, `src/TPUsb/FlashSettings` | state, properties, storage (PA and USB mode, LittleFS) |
| `src/TPUsb/Trace` | trace |
| `src/TPUsb/Config.h` | all other switches |
