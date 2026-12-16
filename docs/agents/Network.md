# Network.md - Network mode (KNXnet/IP over USB network card)

Part of `AGENTS.md`.

Purpose: the second USB mode of the device - a mini network over USB and a KNXnet/IP server on it. Structure, services, error codes, assumptions, what can be checked only on hardware.

Documents: 03_08_02 Core v01.06.02 (hereafter "Core"), 03_08_03 Device Management v01.05.01 (IP assignment: v01.07.03), 03_08_04 Tunnelling v01.07.01, 03_06_03 EMI_IMI v01.04.02, 03_05_01 Resources v01.10.01, 03_08_01 Overview (Tab. 1).

## Two modes, one firmware

The device runs in **one** of two USB modes; which one is stored in flash (default: HID, older states remain readable, see below).

| | HID | Network |
|---|---|---|
| USB | HID interface (+ console with trace) | CDC-NCM network card (+ console with trace) |
| Identifier | `TPUSB_VID`/`TPUSB_PID`, default 7660:1000 | `TPUSB_VID`/`TPUSB_NET_PID`, default 7660:1001 |
| Use | as before, **unchanged** | KNXnet/IP interface that ETS finds by IP search |
| Server | `UsbServer` | `IpServer` (+ `NetStack`) |

The bus part (`CemiServer`, `TpLink`, `Management`, `Device`) is the same.

### Switching

- **Button:** hold 4 to 10 s and **release**. From 4 s the LED blinks fast (every 100 ms): releasing now switches. After 10 s it no longer blinks, releasing then does nothing; from 15 s bootloader. Under 2 s programming mode toggles, 2 to 4 s nothing. The device stores the new mode and restarts.
- **Property:** `PID_TPUSB_MODE` = 251 in the device object, manufacturer-specific like the bootloader property 250 and reachable only over USB or KNXnet/IP device management, never over the bus. Reading: `t p u s b M D` and the current mode (0 HID, 1 network). Writing: `t p u s b M D` and the mode; a wrong key or a wrong mode gives 01h, the same mode is confirmed without anything happening. The device restarts 300 ms after the reply has been collected (after 3 s at the latest). `tools/mode.ps1` reads and switches it (Windows, over USB or with `-Ip`).
- Storage: small LittleFS in flash, see below.

## USB: CDC-NCM with Adafruit TinyUSB

**Feasibility: yes, in one firmware.** Adafruit TinyUSB (version 3.7.4 in core 5.6.0) contains the NCM class (`class/net/ncm_device.c`, `TUD_CDC_NCM_DESCRIPTOR`), enabled with `-D CFG_TUD_NCM=1` (`platformio.ini`). The core also has `lwIP_USB_NCM`; it does not fit here:

| Way | Verdict |
|---|---|
| **Adafruit TinyUSB, own `NcmInterface` in `UsbPort.cpp`, own mini layer instead of lwIP** (chosen) | HID and console stay as they are; no second USB stack |
| `lwIP_USB_NCM` of the core | depends on the core's own `USB.h` with its own mutex and lets lwIP run in a low-priority interrupt; not possible together with Adafruit TinyUSB. Would mean: rewrite HID onto `tusb-hid` of the core and lose the console, for nothing |
| two firmwares | not necessary |

Consequences:
- `tud_network_recv_cb()` runs in the USB interrupt (or under `__usb_mutex`) and only copies into a ring (8 frames of 600 octets, one writer, one reader). If it is full, it returns `false`; the main loop makes up for the acceptance with `tud_network_recv_renew()` under `UsbLock`.
- `tud_network_xmit_cb()` copies synchronously. Sending (`tud_network_can_xmit()`, `tud_network_xmit()`) only from the main loop under `UsbLock`.
- **No** IP code runs in the interrupt and no lwIP; all IP (`NetStack`, `KnxIpServer`) runs in the main loop, as does `TpLink`. The rule "no TinyUSB call without the lock" applies unchanged ([Architecture.md](Architecture.md)).
- In network mode the device reports as a composite device (device class Misc/Common/IAD, `UsbPort::begin`): NCM (control and data interface) and, only in envs with trace, the console; there is no HID then.
- Own PID so that Windows does not pick the remembered driver of the HID mode.
- The firmware answers GET_NTB_PARAMETERS itself, otherwise Windows does not start the card (see "Windows: code 10").

## The mini network (`NetStack`, `AutoIp`)

No fixed addresses: device and computer each choose one from 169.254.0.0/16 (mask 255.255.0.0).

| Layer | Behaviour |
|---|---|
| Ethernet | accepts: own MAC, broadcast, 01:00:5E:00:17:0C (224.0.23.12); learns the MAC of the computer from every frame |
| ARP | finds and defends the own address (see below), answers requests for it |
| IPv4 | own address, broadcast, 224.0.23.12; fragments are discarded, the header checksum is not checked |
| ICMP | only echo (ping) to the own address |
| UDP | port 3671 (KNXnet/IP); everything else is silently discarded |

**No routing, no further services** (no DNS, no TCP, no mDNS). The device never sends anything onto the bus on its own; on the network it only answers, apart from the ARP packets of AutoIP.

**AutoIP (`AutoIp`, RFC 3927):** address from 169.254.1.0 to 169.254.254.255, derived from the Ethernet address and thereby from the chip: different from device to device, normally always the same for one device.

- **Search** (whenever the computer attaches the device): pause of up to 1 s, three ARP probes 1 to 2 s apart, 2 s of waiting, then the address is taken and announced twice (§2.2.1, §2.4). Takes 4 to 7 s. A probe counts only once the computer has collected it: as long as the card is not activated, the search stands still.
- **Conflict during the search:** another host uses or probes the address: take the next one, from the tenth conflict on at most one per minute (§2.2.1).
- **Conflict afterwards:** defend once by an announcement; if the other host insists within 10 s, give the address up and search anew (§2.5 b). Open KNXnet/IP connections end with it (`IpServer::setAddress`).
- ARP replies go to all, not only to the asker (§2.5).
- **Without an address** the device answers nothing and accepts nothing.
- **The computer** finds its address itself: the device is no DHCP server, requests stay unanswered. It thereby gets neither gateway nor DNS, its internet stays as it is. It may also have any other address on the card, the device answers everyone who knows its address.
- Reported in KNXnet/IP: assignment method 8 (AutoIP), capability bit 2 (03_08_03 §2.5.5 to §2.5.7 p. 10-11).
- Trace: `AutoIP 169.254.x.y`, `AutoIP address gone`.

Overview Tab. 1 requires ARP, ICMP and UDP for KNXnet/IP devices; **IGMP is not implemented** (ASSUMPTION: without effect on a point-to-point link with only one computer; the computer sends the multicast to the MAC 01:00:5E:00:17:0C anyway).

## KNXnet/IP server (`KnxIpServer`, port 3671)

Like `UsbServer` without hardware: `IpServer` owns `TpLink`, `CemiServer` and `KnxIpServer`; the datagrams come from `NetStack` or (PC program) from a socket and go back through `UdpOutput`.

### Services (Core p. 23-31; Tunnelling p. 31-34; Device Management p. 24-25)

SEARCH_REQUEST, SEARCH_REQUEST_EXTENDED, DESCRIPTION_REQUEST, CONNECT_REQUEST, CONNECTIONSTATE_REQUEST, DISCONNECT_REQUEST, TUNNELLING_REQUEST/ACK, DEVICE_CONFIGURATION_REQUEST/ACK. Not implemented: routing, KNX IP Secure, TCP, remote diagnosis/configuration.

- **Families in version 1:** Core, Device Management, Tunnelling, each 1. Core version 2 requires TCP; ETS6 then tried TCP (observed on 2026-10-29). The device does not need TCP.
- **Search:** reply with control endpoint, device information (medium TP1, name from the identifier, serial number, PA, MAC, routing multicast 0.0.0.0) and families. SEARCH_REQUEST_EXTENDED: additionally extended device information and the requested DIBs once each; SRPs: programming mode (01h), MAC (02h), service (03h), DIBs (04h); an unknown mandatory condition leads to no reply (Core p. 34-36). The name has at most 30 characters, with transmit lock " (listen)" follows.
- **Description:** device info, families, IP config (03h), IP current config (04h), known addresses (05h), tunnelling info (07h), extended device info (08h). The tunnelling info (slots, maximum APDU, state free/occupied) is read by clients from the description; Core Tab. 4 does not provide it there, like real devices we enter it anyway (ASSUMPTION, not checked against ETS6).
- **HPAI:** 0.0.0.0:0 (route back) means: answer to the source of the datagram; otherwise to the stated address.
- **Connections:** exactly **one tunnel connection** with the physical address of the device (Tunnelling p. 9) and **one device management connection**. Further connections: E_NO_MORE_CONNECTIONS (24h). Supervision: without CONNECTIONSTATE_REQUEST or anything else for 120 s the connection ends with DISCONNECT_REQUEST (Core p. 13-14).
- **Counter and acknowledgement:** start value 0; correct counter: ACK and process; the previous one: ACK only (repetition); otherwise ignore (Tunnelling p. 32-33). Unknown channel: ACK with 21h. When the device sends, it waits 1 s for the ACK (management 10 s) and repeats once (management three times); if it does not come, it ends the connection.
- **Queues:** 12 cEMI messages per connection, 3 of them only for replies and confirmations; with a full queue the new message is dropped (the device holds back nothing that the bus delivers to it).
- **Version:** anything other than 10h in the header is answered with E_VERSION_NOT_SUPPORTED (02h) (Core p. 20).

### Error codes on connecting

| Case | Code |
|---|---|
| unknown connection type (e.g. remote logging, object server) | 22h E_CONNECTION_TYPE |
| tunnel layer raw or unknown | **23h** E_CONNECTION_OPTION |
| second tunnel, second management connection | 24h E_NO_MORE_CONNECTIONS |
| unknown channel | 21h E_CONNECTION_ID |
| version | 02h |

On raw: the specification names 29h (E_TUNNELLING_LAYER) for an unsupported tunnel layer, the conformance tests (TSSH 30106-30108) 23h; both are documented and contradict each other (**ASSUMPTION: 23h**).

### Tunnel and cEMI (Tunnelling p. 31-34; 03_06_03)

- **Link layer:** L_Data.req → TP, L_Data.con and L_Data.ind back. The source address is always that of the device (as in HID; the specification demands "replace 0000" there, we enforce it entirely).
- **Bus monitor (TUNNEL_BUSMONITOR, layer 80h):** the device switches to bus monitor and delivers L_Busmon.ind with additional info; nothing comes as data link layer then. On disconnecting it goes back to normal operation. In bus monitor there is neither L_Data.req nor .con.
- A tunnel accepts only L_Data.req (and M_Reset.req), anything else is acknowledged and not executed.
- After a request over device management `syncMode()` sets the operating mode anew: bus monitor applies only as long as a bus monitor tunnel is open.
- **Device management:** M_PropRead/-Write and M_Reset on the device object (type 0), on the cEMI server object (type 8) and on the KNXnet/IP parameter object (type 11, 03_05_01 §4.9 p. 144): PID 1, 51 (project installation identifier), 52 (PA, writable), 53 (no further addresses), 54 to 69 (IP configuration, MAC, multicast, TTL 16, capabilities, state), 76 (name), 79. PID_MAX_INTERFACE_APDU_LENGTH (68) on the cEMI server: 254 (03_05_01 §4.7.16 p. 123). Replies go to the management connection, never into the tunnel; L_Data.* never go to the management.

## Storage: LittleFS

PA and USB mode are in `/tpusb.cfg` (8 octets: `tps1`, PA, mode, check byte) in a small LittleFS (`board_build.filesystem_size = 0.0625m`, 64 KB, below the old sector). Writing: new file `/tpusb.new`, then rename (an abort leaves the old file), only on a change and only on a quiet bus (2 s rest, after 10 s at the latest). Mounting (and the first formatting) happens in `setup()` before the watchdog is armed; when writing it is fed between the steps.

- Cannot be mounted (remains of a foreign firmware): format. Foreign files stay untouched. An unreadable own file: defaults and an entry in the trace (`stored settings unreadable`); the next change replaces it.
- **Adoption:** if there is no file yet but there is one in the old sector (last sector, record `tpu1`), the PA is adopted from it **once** and written to the file (`address taken over from the old sector`). The old sector is not erased.
- Narrow interface (`SettingsFile`): the tests run without flash.

## ETS

- **HID mode:** ETS needs an entry of the USB identifier in `C:\ProgramData\KNX\Falcon\knx_interfaces.xml` ([Build.md](Build.md) "Name in ETS").
- **Network mode:** ETS finds the interface through the IP search (multicast 224.0.23.12 and unicast) under the name from `TPUSB_NET_NAME`. **No** entry is needed for this. The network card must be selected as network adapter in ETS.
- Windows: the card first tries DHCP and then takes an address from 169.254.0.0/16 itself; it gets **no gateway and no DNS server**; Windows may classify it as "network without internet" and keeps the route to the internet over the other card.

## Windows: code 10 (NTB divisor)

**Symptom:** Windows lists the network card (interface MI_02, service UsbNcm) with code 10, status 0xC0000483 (STATUS_DEVICE_HARDWARE_ERROR); descriptors, console and bus are fine.

**Cause:** since the Windows update KB5124008 `UsbNcm.sys` checks the reply to GET_NTB_PARAMETERS: `wNdpOutDivisor` >= 4 and a power of two (at most `dwNtbOutMaxSize`), `wNdpOutAlignment` >= 4, remainder smaller than the divisor. The TinyUSB version in the core (`class/net/ncm_device.c`, `ntb_parameters`) reports both divisors as 1. Fixed upstream in hathach/tinyusb PR 3914 (both 4, confirmed on RP2040 under Windows 11).

**Correction:** `src/TPUsb/UsbPort.cpp` answers GET_NTB_PARAMETERS with an own table (both divisors 4, otherwise the same values as the library: sizes from `CFG_TUD_NCM_*`, alignment 4, remainder 0). Means: linker wrap `--wrap=netd_control_xfer_cb` (`platformio.ini`); all other requests go to the library. The installed library stays unchanged. `scripts/check_usb_lock.py` checks in the finished program that the driver table points to the replacement function and no longer to that of the library: if the wrap silently drops out on a core update, the build fails. If a newer core contains PR 3914, remove wrap, table and this check.

The reported divisor 4 matches sending: every datagram in the NTB begins at a multiple of 4 (header 12 + NDP 8 + 4 per entry, then size plus `XMIT_ALIGN_OFFSET`).

**Further findings of the library (3.7.4), not fixed, only checked:**
- *PR 4304* (an NTB without datagram blocks reception): applies. `recv_validate_datagram()` lets an NTB without datagram pass, `recv_transfer_datagram_to_glue_logic()` then never releases it ("SOMETHING WENT WRONG"). For us only if the computer sends an empty NTB; Windows normally does not. The effect would be reception standing still until restart.
- *Link message/PR 3761:* the text of the PR was not available; according to the code the message is not lost, we do not call `tud_network_link_state()` (link always up).
- `notification_xmit_state` is **not** reset on alt 0 -> alt 1: after the first sequence (speed, connected) it stays at DONE, a renewed alt 1 (switching the card off and on, standby without bus reset) sends no message any more. Possible for us; the consequence would be a card that Windows lists as "cable unplugged" until the device is replugged or switched. To be checked on hardware.

## Reception stands still after an NTB with several datagrams

**Symptom:** Windows gets the address by DHCP (OFFER, ACK; the device still had a DHCP server then), afterwards no reply to ARP, ping, search any more; main loop and bus keep running.

**Cause:** `recv_transfer_datagram_to_glue_logic()` of the NCM class passes on only **one** datagram per call of `tud_network_recv_renew()`. If an NTB contains several, the rest stays until the application calls `tud_network_recv_renew()` again. With one receive buffer (`CFG_TUD_NCM_OUT_NTB_N` = 1) no new transfer starts then: reception is dead.

**Correction:** `NetRing::receive()` (`src/TPUsb/Network/NetRing.cpp`, called by the callback `tud_network_recv_cb`) calls `tud_network_recv_renew()` after every accepted **or** swallowed (too large) frame. The library catches the nested call (tinyusb issue 2711) and empties the NTB into the ring in one go. With a full ring the callback does **not** call it (endless loop) and reports `false`; `UsbPort::netFront()` makes up for the continued reading under `UsbLock` as soon as there is room again (`resumeNeeded()`), also for the remaining datagrams of the same NTB. Context: the callback runs in the interrupt or under `__usb_mutex`, the nested call only sets a flag there; the other callers (`netd_xfer_cb`, `netFront()`) call it in their own context anyway. In the trace (only with `TPUSB_TRACE`) `network input full` and `network frames too big, dropped` appear, at most once per second.

**Test:** `test_ncm.cpp` compiles the **real** `class/net/ncm_device.c` of the installed library on the PC (`scripts/pc_build.py`, emulated usbd in the test file) and wires the callback like `UsbPort.cpp`: NTB with 1, 3 and 6 datagrams and then a further, too large frame in the middle of the NTB, full ring in the middle of the NTB (12 datagrams) and continued reading after emptying, order and content. With the old callback (without `renew`) four of these tests are red. The callback itself is in `UsbPort.cpp` and is reproduced only through `NetRing::receive()` with the same call.

**Open (PR 4304):** an NTB without datagram passes the check of the class and is never released; afterwards reception stands still until restart (`test_empty_ntb_blocks_the_library` shows it). A safeguard in the project is not possible, the state is `static` in the library. Windows normally does not send an empty NTB.

## Name of the card and hang at the bootloader

- **Name:** Windows forms the card name from iManufacturer, space and the interface string of the NCM (measured: "OpenKNX tpusb network"). The interface string is `TPUSB_NET_ADAPTER` (default "USB Interface", so "OpenKNX USB Interface") and reaches the descriptor through `DeviceIdentity::_network._adapterText`. The name in the IP search of ETS is independent of it (`TPUSB_NET_NAME`).
- **Hang at 1200 baud (network mode):** after opening the console at 1200 baud no boot mode came, opening the COM port failed afterwards, the device stayed attached. The pattern fits a deadlock in the callback: `tud_cdc_line_state_cb` calls `TinyUSB_Port_EnterDFU()` from `tud_task()` (interrupt or under `__usb_mutex`); the firmware's version switched off the watchdog there and called `reset_usb_boot()`. If the jump does not get through, the lock stays taken, the main loop hangs in `UsbLock`, and nothing restarts. **Why the jump did not get through is not documented (ASSUMPTION).** Observed on 2026-12-16 with stalled reception (NTB error, see above); after the correction of reception the 1200-baud way worked on the device even with the old callback without a hang. So the hang occurred only with stalled reception; the cause remains open, the new way remains as a safeguard. Remedy independent of the cause: the callback only sets a flag, `enterBootloader()` in the main loop stores, detaches USB, feeds the watchdog until right before the jump. If the main loop deadlocks before that, the watchdog catches it. **Open on hardware:** whether the jump from the main loop succeeds in network mode; and whether the watchdog keeps running in the bootloader after `reset_usb_boot()` - which is why switching it off stays right before.

## ASSUMPTIONS

- two devices on one computer: both cards are in 169.254.0.0/16, programs must be bound to the right card (ETS chooses the card)
- IGMP not implemented (see above)
- error code 23h on raw/other layers (contradiction Core 29h)
- tunnelling info and extended device info in the description (not checked against ETS6)
- the source address in the tunnel is always that of the device
- the mask 0310h is kept in network mode (TP1 interface, as in HID)
- tunnel address = PA of the device (scheme A)
- the repetitions without ACK of the management (3 times, 10 s) according to Device Management p. 24-25, same as the tunnel pattern

## Checkable only on hardware

**AutoIP: how long Windows takes after plugging in until it has its own address, and the search by ETS6 over 169.254 addresses.** Everything concerning USB: attaching the NCM device under Windows 11 (driver "USB Ethernet/RNDIS Gadget" or the built-in NCM driver), behaviour of the Windows firewall and of the network profile without gateway, ETS6 with the IP search over this card, throughput in bus monitor (NTB sizes), changing the mode during operation (restart over `rp2040.reboot()`: the trace may show "restarted by watchdog" because the core performs the restart through the watchdog), writing and first formatting of LittleFS with USB running (flash erase blocks interrupts and XIP), adopting a PA from the old sector.

Checked without hardware: `pio test -e native` (network, KNXnet/IP, mode switch, storage); the KNXnet/IP server also runs on the loopback interface in the PC program ([Testing.md](Testing.md)).
