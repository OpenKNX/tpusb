# AGENTS.md

Guide for AI agents working in this repository. The details are in sub-files - read the matching one
before you change anything in its area.

## Project

`tpusb` is firmware for the RP2040 in the OpenKNX UP1 (also the PiPico-BCU-Connector, only the pins differ). It turns it into a KNX USB interface (HID ↔ KNX TP)
and serves as a real counterpart for testing programs that use such interfaces. Switchable (hold the button
4 to 10 s and release, or property 251) it reports itself instead as a USB network card with a KNXnet/IP server
(`docs/agents/Network.md`); the HID mode must not change because of it.

Limits:
- no knx stack, no application; on the bus only the library [tpuart](https://github.com/OpenKNX/tpuart)
- cEMI only, no EMI1/EMI2
- no heap and no STL in the data path, never block; with a full buffer, what `docs/agents/UsbCemi.md` specifies applies
- build only what is needed
- TinyUSB (also `Serial`) only in `src/TPUsb/UsbPort.cpp` and only under `UsbLock`, otherwise the device hangs (`docs/agents/Architecture.md`)
- network: no lwIP, no IP code in the interrupt; own address by AutoIP (RFC 3927), no DHCP server, so the computer **never** gets a gateway or DNS from the device; no routing, no secure, no TCP

## Sub-files

Deliberately not included with `@`, so that they enter the context only when needed.

| File | Content |
|---|---|
| `docs/agents/Architecture.md` | data flow, contexts, USB lock, watchdog, buffers, source files |
| `docs/agents/UsbCemi.md` | HID, device features, cEMI codes, properties |
| `docs/agents/Tp.md` | sending, acknowledgements, bus monitor, timestamps |
| `docs/agents/Network.md` | network mode: NCM, mini network, KNXnet/IP, switching, assumptions |
| `docs/agents/Address.md` | physical address: USB, bus, storage in flash |
| `docs/agents/Build.md` | building, envs, name and identifier, switches, flashing, bootloader, pins, button, LED, version and dependencies, licence |
| `docs/agents/Testing.md` | tests, PC program, trace, comparison |
| `docs/agents/Decisions.md` | decisions, ASSUMPTIONS, what can be checked only on hardware |

`README.md` is for users of the device only; everything about developing belongs here and in `docs/agents/`.

## Safety

- **Never send onto a real bus unasked.** Do not flash and do not open connected devices unless the
  user explicitly demands it. For checking there are the tests and the PC program (`docs/agents/Testing.md`).
- `TpLink::handOver()` is the only place that calls `pushTransmitQueue()` - this must stay so.
- Every firmware can send; there is no listen-only version.
- **Borrowed USB identifiers** (foreign manufacturer, e.g. 16D0:0491) stay only in `platformio.local.ini` (not in git), and
  a firmware built that way is never passed on. The default 7660:1000/1001 is internal only (the owner of the VID cannot be
  established publicly), not for a product; the note on this is at the top of `src/main.cpp`.
- The firmware never sends anything onto the bus on its own; neither do KNXnet/IP, AutoIP and the mode switch.

## Language

Everything in this repository is English: documentation, comments, all output of firmware, scripts and tools
(also USB texts and test messages), commit messages. Identifiers are English, members carry a leading `_`.
Unproven statements about bus behaviour are marked **ASSUMPTION** in code and in `docs/agents/Decisions.md`.

## Calls

```
pio run -e develop_UP1                                       # firmware with trace
pio test -e native                                           # tests on the chip emulator
pio run -e host                                              # the device as a PC program
```

## Evidence

Back statements on the protocol with document, section and page of the KNX specification or the data sheet - only the
reference, no text from them. What cannot be documented is marked as **ASSUMPTION** (code and
`docs/agents/Decisions.md`).

## Code style

- **Every member variable carries the prefix `_`**, without exception.
- Comments, documentation and identifiers are English.
- Namespaces as in tpuart: everything in `TPUsb` under `src/TPUsb/`, every subfolder is a namespace of the same name (`TPUsb::Hid`, `TPUsb::Network`); includes always with the full path (`"TPUsb/Hid/HidFrame.h"`). Only `src/main.cpp` lies outside. Macros keep the prefix `TPUSB_`.
- No heap and no STL in the data path (see Project), the test code (`test/`, `tools/host/`) may use them.

## Way of working in this project

- `library.json`, `CHANGELOG.md` and the tpuart version in `platformio.ini` are maintained together on every change of version or dependency; details in `docs/agents/Build.md` ("Version and dependencies"). `scripts/pc_build.py` stops the PC builds if they diverge.
- `CHANGELOG.md` is written from the user's point of view in the style of tpuart (`* New:`, `* Change:`, `* Fix:`, `* Note:`).
- Licence: the source of tpusb is EUPL-1.2 (`LICENSE`), the finished firmware contains tpuart (GPLv3) and is passed on under the GPLv3 (`docs/agents/Build.md` "Licence"). Do not change the `LICENSE` text and do not relabel foreign code.
- Before a change in an area, read its sub-file; after a change in behaviour, update the sub-file in the same step.
- Verify with `pio test -e native` and a build of `develop_UP1`; flash nothing and open no USB device unless the user demands it.
