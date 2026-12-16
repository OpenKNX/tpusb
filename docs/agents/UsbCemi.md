# UsbCemi.md - USB and cEMI

Part of `AGENTS.md`.

Purpose: which messages the device understands on USB, what it answers and where that is in the KNX specification.

Documents: 09_03 Couplers v01.04.04, 03_06_03 EMI_IMI v01.04.02, 03_05_01 Resources v01.10.01, 06 Profiles v02.02.01.

## HID

- one input and one output report, report ID 01h, 64 octets (09_03 §3.4.1)
- messages of up to five reports, sequence from 1; what does not fit is discarded (test cases p. 40-42)
- only protocol version 0, manufacturer code 0000h in the frame
- EP0 has 64 instead of 8 octets
- TinyUSB is called only in `src/TPUsb/UsbPort.cpp` and only under the lock ([Architecture.md](Architecture.md))

## Device features (09_03 §3.5.3 p. 28-35)

| Feature | Reply |
|---|---|
| 01 Supported EMI | `00 04`, cEMI only |
| 02 Device Descriptor | `TPUSB_MASK`, default `03 10` |
| 03 Bus Status | 1 if the TPUART is on the bus and the operating mode is not FFh (test case p. 53); changes come unsolicited as info |
| 04 Manufacturer | KNX manufacturer code from `src/main.cpp`, default `00 FA` ([Build.md](Build.md)) |
| 05 Active EMI | `03`; setting has no effect (p. 34) |

Unknown features stay without reply (ASSUMPTION).

**Mask 0310h:** "TP1 USB interface v1" (03_05_01 Table 7 p. 25), the TP interface profile with requirements in 06 Profiles §8.2. The master data of ETS lists it as "cEMI Server" for TP (MV-0310).

## cEMI messages (03_06_03 §4.1)

| Code | | |
|---|---|---|
| 11h | L_Data.req | source address is always the own one (p. 78); additional info is skipped |
| 2Eh | L_Data.con | error bit if nobody acknowledged. With a faulty bus it does not come (p. 75) |
| 29h | L_Data.ind | groups and broadcast all, individually addressed only to the own address; repetitions only once (p. 81) |
| 2Bh | L_Busmon.ind | only in bus monitor, see [Tp.md](Tp.md) |
| FCh/FBh, F6h/F5h | M_PropRead, M_PropWrite | error codes p. 109 |
| F8h, F9h/FAh | M_FuncProp | there is no function property: reply without data (p. 111) |
| F1h/F0h | M_Reset | aborts everything, initial state, then M_Reset.ind (p. 111) |

Unknown codes are skipped (p. 60). An APDU length of 255 is confirmed negatively and not sent (03_02_02 p. 38).

`r = 0` in control 1 (do not repeat) has no effect, the library always repeats; p. 79 footnote a allows this.

## Properties

`rw` means writable. Both objects contain the same address.

| Object | PID | |
|---|---|---|
| 0 Device | 1 | object type |
| | 11, 12 | serial number (manufacturer code and flash ID), manufacturer code |
| | 54 rw | programming mode |
| | 56 | largest APDU, 254 |
| | 57 rw, 58 rw | physical address, two halves (03_06_03 Table 15 p. 114) |
| | 71, 83 | object list, mask |
| | 250 rw | manufacturer-specific, starts the bootloader ([Build.md](Build.md)); only over USB or KNXnet/IP device management. Number from the free range (03_07_01 v02.01.01 §2.1.7.2.6 p. 18, 06_02_01 v01.01.01 p. 7) |
| | 251 rw | manufacturer-specific, switch the USB mode ([Network.md](Network.md)); like 250, never over the bus |
| 8 cEMI Server | 1 | object type |
| | 51, 53 | medium TP1, availability of the medium |
| | 52 rw | operating mode (Table 17 p. 116) |
| | 54 | additional infos 03h and 04h |
| | 57 rw, 58 rw | physical address (03_05_01 §4.7.6, §4.7.7) |
| | 64 | supported operating modes |

Operating modes: 00h data link layer, 01h bus monitor, FFh none (nothing comes from the bus, sending works). 02h and 06h are known but not supported and give error 06h (09_03 p. 36). After disconnecting and after M_Reset 00h applies again.

In network mode the KNXnet/IP parameter object (type 11) and PID 68/69 on the cEMI server are added; the HID mode does not change because of it ([Network.md](Network.md)).
