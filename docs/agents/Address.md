# Address.md - Physical address

Part of `AGENTS.md`.

Purpose: how the address is assigned and stored, and where that deviates from the specification (`src/TPUsb/Management`, `src/TPUsb/AddressStore`).

Documents: 03_05_01 Resources v01.10.01, 03_05_02 Management Procedures v02.01.02, 03_03_04 Transport Layer v01.02.03, 03_03_07 Application Layer v02.01.01.

As delivered the device has no address: it is 15.15.255 (FFFFh, `UNASSIGNED_ADDRESS` in `src/TPUsb/DeviceIdentity.h`), the default of a device to which none has been assigned (03_05_01 §3.3 Table 3 p. 20; resetting by FFFFh: 03_05_02 §2.18 p. 33). There is deliberately no build flag for another default. Until one is assigned it sends with 15.15.255 as source. **Before sending, assign an address that fits the line and is free.**

The address and the USB mode are in one file: a device whose mode was switched with an older build may have its former default 1.0.230 stored there. It stays until another one is assigned (FFFFh resets it).

## Three ways

| Way | |
|---|---|
| **USB, property** | M_PropWrite on PID 57 (area, line) and 58 (device), object 0 or 8; does not touch the bus |
| **Bus** | switch programming mode on (button) and the usual procedure (03_05_02 §2.3 p. 13-15), or via the serial number (§2.5 p. 16-17) |
| **own interface** | the same services as L_Data.req, to the own address or as broadcast |

With the third way a telegram to the own address stays in the device: positive confirmation, replies as L_Data.ind with the own address as source. A broadcast additionally goes onto the bus. If the device accepts it itself, the confirmation is always positive. Both are ASSUMPTION, the specification says nothing about it.

## Services

- broadcast: A_IndividualAddress_Read/_Write (programming mode only), A_IndividualAddressSerialNumber_Read/_Write
- to the own address, with and without connection: A_DeviceDescriptor_Read, A_PropertyValue_Read/_Write on the device object, A_Restart

Over the bus only PID 54 (programming mode) is writable; the cEMI server object is not reachable from there (03_05_01 §4.7.6.3.3 p. 115). A_Restart ends the connection and programming mode but does not really restart the device, otherwise the USB connection would break.

## Deviation from the specification

Telegrams to the address of an interface belong to the computer, including a foreign T_Connect (03_05_01 §4.7.6.3.2, §4.7.6.3.3 p. 114-115). tpusb nevertheless answers the named services itself so that it can be managed like an ordinary device. Everything else goes to the computer.

Therefore **transport layer style 3** applies (03_03_04 §5.4.3 p. 24): the computer uses the same address for its own connections to other devices. Without an own connection tpusb must stay silent; style 1 would answer with T_Disconnect and tear them down.

## Storage in flash

- file `/tpusb.cfg` in a small LittleFS (64 KB), which also holds the USB mode ([Network.md](Network.md) "Storage"); restart and flashing again leave it alone
- written only on a change, after 2 s of rest, after 10 s at the latest; the new address applies immediately
- fail-safe: write a new file, then rename; an aborted file leaves the old one valid
- **Adoption:** an address in the old sector (record `tpu1`, the storage before LittleFS) is adopted once if there is no file yet; the old sector stays untouched
- while writing, erasing blocks interrupts, about 45 ms per block; reception from the TPUART continues by DMA
- Over KNXnet/IP the address can also be written with PID 52 in the parameter object (type 11)
