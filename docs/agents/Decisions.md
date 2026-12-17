# Decisions.md - Decisions and assumptions

Part of `AGENTS.md`.

Purpose: why something is the way it is, what is not documented and what still has to be checked on hardware.

## Decisions

| | Reason |
|---|---|
| cEMI only | suffices for the purpose; EMI1/EMI2 would each bring an own conversion |
| mask 0310h | only TP interface profile with requirements ([UsbCemi.md](UsbCemi.md)) |
| no built-in physical address, 15.15.255 as delivered | decision of the user; an invented address could collide on a line ([Address.md](Address.md)) |
| do not acknowledge group telegrams, address not into the chip | [Tp.md](Tp.md) "Acknowledgements" |
| answer address services itself, against 03_05_01 §4.7.6.3 | wish: manageable like an ordinary device ([Address.md](Address.md)) |
| give the library only one telegram at a time | unambiguous confirmations, order is kept |
| send nothing after a bus failure | the order is stale, the computer has given it up |
| bootloader over a manufacturer-specific property instead of a serial interface | works in every version, and the device stays a pure HID device |
| its PID is 250 | the documents name the free range differently (155-255 or 201-255), 250 lies in both |
| TinyUSB only under the lock, `yield()` of the core replaced | otherwise main loop and interrupt deadlock ([Architecture.md](Architecture.md)) |
| watchdog with 2 s | a hang would otherwise mean unplugging the device; the deadline is five times the longest permitted pause |
| network mode: Adafruit TinyUSB with NCM (`CFG_TUD_NCM`), own `NcmInterface`, own mini layer instead of lwIP | `lwIP_USB_NCM` of the core needs the core's own USB stack; HID and console would not remain ([Network.md](Network.md)) |
| both modes in **one** firmware, switchable | wish of the user; the mode is in flash, switching by button (4 to 10 s, release) or property 251 |
| no IP code in the interrupt, no lwIP | same reason as the USB lock: nothing in the interrupt that can hold up the main loop |
| KNXnet/IP core, device management, tunnelling in version 1, no TCP | core v2 requires TCP; ETS6 then tried it; the device does not need it |
| own IP address by AutoIP (RFC 3927), no fixed addresses and no DHCP server | decision of the user: several devices at once, no collision with an existing network, conformant; **no gateway, no DNS** for the computer, it keeps its route to the internet. Price: the computer first tries DHCP and only then takes an address itself. Handing out 169.254 addresses by DHCP would be faster, but RFC 3927 §1.6 advises against it |
| neither DHCP client nor fixed IP address, against Core §8.5.1.1 and §8.5.1.2 p. 47 | at the other end there is exactly one computer, normally without DHCP server |
| settings in LittleFS instead of an own sector format | one storage for PA and USB mode, fail-safe (new file, then rename); the old sector is read once |
| error code 23h on raw | specification (29h) and tunnelling description (23h) contradict each other |
| default 7660:1000 (HID), 7660:1001 (network) | decision of the user; internal only (owner of the VID not publicly establishable), not for a product |
| name in the IP search "OpenKNX USB Interface" (equal to the USB name of the HID mode) | wish of the user; `TPUSB_NET_NAME` remains independently adjustable |
| source address in the tunnel always that of the device | as in HID; the specification demands only replacing 0000 |
| licence of the source: EUPL-1.2, firmware under GPLv3 | tpuart (GPLv3) is linked in firmly; the EUPL-1.2 lists the GPLv3 as compatible licence ([Build.md](Build.md) "Licence") |
| library.json, CHANGELOG.md and the tpuart version maintained together | one place to look, guarded by `scripts/pc_build.py` ([Build.md](Build.md) "Version and dependencies") |
| boards: UP1 and PiPico-BCU-Connector only, envs with pins as build flags, RP2040 only | decision of the user; RP2350 (Pico 2) and W variants were not requested and `Interface::RP2040`, clock and `UsbLock` are not checked there |
| no listen-only version (transmit lock) | decision of the user: two devices, no further variants; every firmware sends |
| everything in the repository is English | decision of the user (documentation, comments, output, commit messages) |

## ASSUMPTIONS

Not documented by specification or measurement:

- L_Data.req to the own address: positive confirmation, replies as L_Data.ind, nothing on the bus
- broadcast that the device accepts itself: always positive confirmation
- unknown device feature: no reply
- if the confirmation of the chip comes too late, the telegram counts as not delivered
- timestamp in bus monitor under the assumption of octets without gaps; an invalid frame sets the F bit
- A_Restart without a real restart cannot be distinguished from outside
- the UP1 has at least 2 MB flash (board `pico`)
- IGMP not implemented: without effect on a point-to-point link
- tunnelling info and extended device info are in the description (as with real devices, not checked against ETS6)
- in network mode the mask 0310h remains
- the cause of the hang at the bootloader call in network mode (see [Network.md](Network.md) "Name of the card and hang at the bootloader")

## Clarified

- ETS6 uses the local entry in `knx_interfaces.xml` (seen on the device, 2026-12-16); the file carries a version number, an ETS update probably overwrites it ([Build.md](Build.md) "Name in ETS").

## Checkable only on hardware

USB attachment under Windows and in ETS, **`tools/mode.ps1`, `tools/bootloader.ps1` and `tools/upload-firmware.ps1` on a real USB device and drive (checked only against the PC program, over a pipe and UDP, with a folder as drive)**, **assigning the PA in the interface settings of ETS (the way in the README, no knxprod)**, rebuilding the USB configuration at start, UART on the real TPUART, writing to flash during running traffic, endurance run in bus monitor with trace, restart by the watchdog and its reason in the trace (also that it is not wrongly there after flashing), **switching the USB mode by button (4 to 10 s, release) - nobody has tried it on the device yet; switching from network to HID by software (property 251 over KNXnet/IP) has been checked on the device**, LED, accuracy of the timestamps.

PiPico-BCU-Connector: everything (pins, LED, button, UART at 19200/38400 baud with the NCN51xx, flash layout with a 2 MB Pico, the old address sector on boards with foreign content, the button on circuit board V00.03); the envs have only been built, the pins taken from OGM-HardwareConfig.

Network mode additionally: attaching the NCM device under Windows 11, Windows firewall and network profile without gateway, ETS6 with the IP search over the card, changing the mode during operation (and whether the restart over `rp2040.reboot()` appears in the trace as "restarted by watchdog"), first formatting and writing of LittleFS with USB running and against the 2 s watchdog, adopting a PA from the old sector ([Network.md](Network.md)).
