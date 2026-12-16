# Testing.md - Testing

Part of `AGENTS.md`.

Purpose: checking without hardware, and recording and comparing on the device what two programs do.

The replacement headers for the PC builds (`Arduino.h`, TinyUSB settings) are in `test/test_tpusb/native/` (as in tpuart); tests and PC program both use them.

## Tests

`pio test -e native` runs the whole firmware except `main.cpp` and `UsbPort` on the chip emulator of tpuart (NCN5130 on a line in the process, clock set by hand). Test rig: `test/test_tpusb/Rig.h`.

| File | |
|---|---|
| `test_protocol.cpp` | HID rules, features, properties, test cases of the specification, trace |
| `test_link.cpp` | sending, receiving, acknowledgements, bus failure, bus monitor, full output |
| `test_bootloader.cpp` | the command that starts the bootloader; without effect from the bus |
| `test_management.cpp` | address assignment in all ways, storage (file format, adoption from the old sector) |
| `test_network.cpp` | mini network: ARP, ICMP echo, UDP, multicast, fragments, full queue, AutoIP (probing, announcing, conflict, defence, rate limit), no DHCP answer |
| `test_knxip.cpp` | KNXnet/IP: search (also extended), description, connections and error codes, tunnel (counter, repetition, timeout), bus monitor, device management, bootloader command |
| `test_ncm.cpp` | reception of the USB network card with the real NCM class of TinyUSB (compiled on the PC): NTB with several datagrams, too large frames, full ring, empty NTB |
| `test_mode.cpp` | button sequences (4-10 s window), property 251 over HID, storage of the USB mode |

## PC program

`pio run -e host` builds the device as a program that reads and writes HID reports as text lines (`--help` shows all lines). Without options it has its own line, with `--virtual <ip>:<port>` it attaches to a TP line over TCP (`Emulator::Bus::Tcp` of tpuart). It opens no USB and no bus.

With `--knxip <port>` the KNXnet/IP server runs instead on a UDP socket on **127.0.0.1** (loopback only: bound there, sent only to 127.x; a multicast or an address in the LAN is never used). The lines `BUS`, `VOLT`, `ACK`, `PROG` continue to apply; `MODE 0|1` reports the restart into the other mode.

## Trace

Envs with trace output every HID report on the serial interface, with µs since start:

```
1234567 H>D [64] 01 13 09 00 08 00 01 0F 01 00 00 03
1234601 D>H [64] 01 13 0A 00 08 00 02 0F 02 00 00 03 01
1250000 # bus connected
```

`H>D` comes from the computer, `D>H` goes to it; trailing zeros are omitted, the length is in brackets. `#` is an event, `# lost n` a gap, `# restarted by watchdog` a preceding hang. Without an open console the last 160 entries are kept.

## Compare two programs

1. Flash an env with trace, open the console and record.
2. Perform an action in the first program (e.g. connect in ETS), save the trace.
3. The same in the second program, as a second file.
4. Compare both line by line: order and content of the messages, and the gaps from the timestamps.

Traces contain the traffic of the own installation; `*.log` is therefore excluded from git.
