# Build.md - Building and flashing

Part of `AGENTS.md`.

Purpose: environments, name and identifier, switches, pins, bootloader, operation on the device, version and licence.

## Building

[PlatformIO](https://platformio.org) is needed. The firmware is built with:

```
pio run -e release_UP1      # result: .pio/build/release_UP1/firmware.uf2
```

| Env | device | trace |
|---|---|---|
| `develop_UP1` (default) | OpenKNX UP1 | yes |
| `release_UP1` | OpenKNX UP1 | no |
| `develop_PIPICO_BCU_CONNECTOR` | OpenKNX PiPico-BCU-Connector | yes |
| `release_PIPICO_BCU_CONNECTOR` | OpenKNX PiPico-BCU-Connector | no |
| `host`, `native` | PC program and tests ([Testing.md](Testing.md)) | |

**Every firmware sends onto the bus.** The envs are named as in the other OpenKNX repositories: `develop_` (with trace) or `release_`, then the device as in OGM-HardwareConfig. The boards differ only in the pins (see "Pins"). `scripts/check_usb_lock.py` runs for every env that extends `[rp2040]`. Only the RP2040 is supported: Raspberry Pi Pico 2 (RP2350) and the W variants are not set up because they were not requested and `Interface::RP2040`, the clock and `UsbLock` have not been checked there.

With trace the device additionally has a serial interface, without it is a pure HID device or a pure network card.

Every firmware can do **both**: HID interface or USB network card with KNXnet/IP ([Network.md](Network.md)). Which one is stored in flash and can be switched (see "Button and LED").

Before the device is used on a bus, **the physical address must fit the line and be free** ([Address.md](Address.md)).

## Setting name and identifier

Everything the device reports itself as is at the very top of `src/main.cpp`. Change it there or set it as build flag:

| Flag | Default | |
|---|---|---|
| `TPUSB_VID`, `TPUSB_PID` | `0x7660`, `0x1000` | USB identifier of the HID mode |
| `TPUSB_NET_PID` | `0x1001` | USB PID of the network mode (own, so that Windows does not take the driver of the HID mode) |
| `TPUSB_USB_MANUFACTURER` | "OpenKNX" | USB manufacturer, at most 32 characters |
| `TPUSB_USB_PRODUCT` | "OpenKNX USB Interface" | USB product name, at most 32 characters |
| `TPUSB_NET_USB_PRODUCT` | "OpenKNX USB Network" | USB product name of the network mode, likewise |
| `TPUSB_NET_ADAPTER` | "USB Interface" | name of the network card in Windows: USB manufacturer + space + this text, so "OpenKNX USB Interface"; at most 32 characters |
| `TPUSB_NET_NAME` | "OpenKNX USB Interface" | name in the IP search of ETS, at most 30 characters |
| `TPUSB_MANUFACTURER` | `0x00FA` | KNX manufacturer code |

As flag in an own env in `platformio.local.ini`:

```ini
[env:develop_UP1_own_name]
extends = rp2040
build_flags =
  ${rp2040.build_flags}
  -D TPUSB_VID=0x16D0
  -D TPUSB_PID=0x0491
  -D TPUSB_USB_PRODUCT='"My Interface"'
```

**7660:1000 (HID) and 7660:1001 (network) are for internal use only.** The owner of VID 7660 cannot be established publicly (the ETS list names the KNX Association, usb.ids has no entry); it therefore does not belong in a product. Foreign identifiers (like 16D0:0491 above) only for your own tests, never pass them on. Whoever passes devices on needs an own identifier.

### Name in ETS

ETS recognises KNX USB interfaces only through its list of VID and PID and shows the name from this list, not the USB text. It also uses the local entry in `C:\ProgramData\KNX\Falcon\knx_interfaces.xml` (seen on the device, 2026-12-16). The file carries a version number; an ETS update probably overwrites it and deletes the entry.

ETS does not know 7660:1000. Two ways:

1. **Register once per PC:** `powershell -ExecutionPolicy Bypass -File tools\add-interface-to-ets.ps1` (parameters `-VendorId`, `-ProductId`, `-Manufacturer`, `-Name`, `-File`, `-Remove`, `-Force`), then restart ETS. The script adds inside `<Interfaces>` (by hand it works just as well):

```xml
<Interface VendorID="7660" ProductID="1000" KnxManufacturer="00FA" DefaultDisplayText="OpenKNX USB Interface">
  <Translation Language="en-US" Text="OpenKNX USB Interface"/>
</Interface>
```

2. **Take an identifier that is already in the list:** 7660:0002 (ETS shows "KNX RF - USB Interface") or one from another manufacturer, e.g. MDT with 16D0:0491 and KNX manufacturer code 0083 ("MDT KNX_USB_Interface"). Only for your own test, never pass it on.

Network mode does not need this: ETS finds it through the IP search under `TPUSB_NET_NAME`.

## Switches (`src/TPUsb/Config.h`)

| Flag | Default | |
|---|---|---|
| `TPUSB_TRACE` | 0 | trace |
| `TPUSB_ACK_GROUPS` | 0 | 1 = acknowledge every group telegram |
| `TPUSB_MASK` | `0x0310` | mask ([UsbCemi.md](UsbCemi.md)) |
| `TPUSB_PIN_TX`, `_RX`, `_LED`, `_BUTTON` | 0, 1, 6, 7 | pins (`src/main.cpp`) |

Own envs belong in `platformio.local.ini` (not in git, may be missing). **A borrowed USB identifier only there and only for your own test; never pass on a firmware built that way.**

`scripts/check_usb_lock.py` switches off the PlatformIO build cache for linking: fetched from the cache, neither its check would run nor would the UF2 be created.

## GitHub Action

`.github/workflows/build.yml` runs on every push and pull request (or by hand) with separate jobs: the tests, one build per device (`release_UP1`, `release_PIPICO_BCU_CONNECTOR`) and the release zip. The two `.uf2` files and the zip are attached to the run.

**The zip** (`scripts/build_release.py`, `tpusb-<Release|Beta>-<version>.zip`) is structured like the releases of the other OpenKNX devices (OGM-Common): `Firmware/<device>/` with the `.uf2` file and `USB-Upload-Firmware.ps1`, the scripts behind it in `data/`, `Readme-Release.txt`, and `add-interface-to-ets.ps1` for ETS. The upload is done by the own `tools/upload-firmware.ps1`: the generic script of OGM-Common looks for the USB vendor of the Pico (2E8A) and would not find tpusb.

**Releases are made by tag:** a tag that equals `version` in `library.json` (without `v`, e.g. `0.1.0`) creates the GitHub release with the zip once tests and builds have passed. With a section in `CHANGELOG.md` its text becomes the release notes; as long as that section says `unreleased`, the job stops. Without a section it becomes a pre-release (test version).

Only PlatformIO is needed; its version is fixed in the file.

## Version and dependencies

`library.json`, `CHANGELOG.md` and the tpuart version in `platformio.ini` are maintained together on every change of version or dependency:

- `library.json`: `version` (currently 0.2.0, a test version; the first release will be 1.0.0) and `dependencies` (`TPUart` at the same tag as in `platformio.ini`, currently 2.1.0). The firmware is not a library; the file only states name, version, licence, platform and dependency in the form the other OpenKNX repositories use. The firmware does not embed the version.
- `CHANGELOG.md`: one section per version in the style of tpuart (`## <version>: <date>`, lines `* New:`, `* Change:`, `* Fix:`, `* Note:`), from the user's point of view; until release `## 1.0.0: unreleased`.
- `platformio.ini`: the `lib_deps` of `[rp2040]` and `[pc]` name the same tpuart tag.

`scripts/pc_build.py` (a pre script of the PC envs `native` and `host`) stops the build with an error if the tpuart tag in `library.json` and in `platformio.ini` diverge or if the version in `library.json` differs from the first section of `CHANGELOG.md`. As long as that section is `unreleased`, `library.json` may carry a lower test version.

## Licence

The source code of tpusb is under the **EUPL-1.2** (`LICENSE`, unchanged text of the European Union Public Licence v. 1.2). The firmware links the library **tpuart (GPLv3)** firmly into the binary. The EUPL-1.2 lists the GPL v. 2 and v. 3 in its appendix as compatible licences (Article 5, appendix "Compatible Licences"); if the work is combined with a work under a compatible licence, the combination may be distributed under that licence, and its obligations prevail. The finished firmware (UF2) is therefore passed on under the **GPLv3**, with the source code of tpusb and tpuart available. The same applies to the other libraries linked in (arduino-pico core and Adafruit TinyUSB, MIT and similar permissive licences).

## Pins

Authoritative are the files of OGM-HardwareConfig. The envs set the pins as `-D TPUSB_PIN_*`; without flags the UP1 values apply.

| Board (env) | UART0 TX, RX | LED (HIGH = on) | Button (to GND) | SAVE of the TPUART (not used) |
|---|---|---|---|---|
| OpenKNX UP1 (`*_UP1*`), `OKNXHW_UP1_CONTROLLER2040` in `UP1.h` | 0, 1 | 6 | 7 | 5 |
| PiPico-BCU-Connector (`*_PIPICO_BCU_CONNECTOR*`), `DEVICE_PIPICO_BCU_CONNECTOR` in `OpenKNX/misc.h` | 0, 1 | 21 | 22 | 20 |

The firmware uses an internal pull-up for the button on both boards. Details of the UP1:

| | Pin | |
|---|---|---|
| UART TX, RX | 0, 1 | |
| SAVE of the TPUART | 5 | not used by tpusb |
| LED | 6 | on at HIGH |
| Button | 7 | pressed at LOW, internal pull-up |

Only TX and LED are outputs. The firmware does not touch any other pin, they stay in the state after reset (input with pull-down).

The UP1-TAS-4x does not use this block but has an own assignment for LED and button in `UP1.h`. Other parts sit on 6 and 7 there: set the values from there as `-D TPUSB_PIN_LED=…` and `-D TPUSB_PIN_BUTTON=…`, otherwise do not flash.

## Flashing and bootloader

The bootloader can be reached in several ways; the device then reports as a drive onto which `firmware.uf2` is copied:
- **over USB, in every version:** by writing property 250 (see below); in network mode the same property over KNXnet/IP device management, see [Network.md](Network.md)
- with trace also over the serial interface, as PlatformIO does it when flashing (open briefly at 1200 baud); the callback only sets a flag, the main loop detaches USB and then jumps into the bootloader ([Architecture.md](Architecture.md) "Watchdog")
- hold the button and plug in USB
- hold the button 15 s during operation
- BOOTSEL, as long as another firmware is still running

### Command over USB

The computer writes with M_PropWrite the fixed key `tpusbBTL` (8 octets) to the manufacturer-specific property 250 in the device object (`src/TPUsb/CemiServer.h`). The device answers and starts the bootloader 100 ms after the reply has been collected; an address not yet stored is written beforehand. There is no additional USB interface for it.

- Wrong key: normal rejection with error 01h (03_06_03 p. 109), otherwise nothing happens.
- Over the bus the property does not exist, not even for reading and not in programming mode.
- Read, it returns "tpusb" (filled up with zeros to 8 octets). Check this before writing: other interfaces can be plugged in under the same identifier.
- Disconnect other programs from the interface beforehand.
- A version without this command needs the button once.
- `tools/bootloader.ps1` does all this (Windows, over USB or with `-Ip` over KNXnet/IP device management); the shared part is in `tools/common.ps1`. If key or property change in `CemiServer.h`, adapt the scripts as well.

**PiPico-BCU-Connector:** carries a Raspberry Pi Pico and a NanoBCU or MicroBCU (OpenKNX wiki "PiPico-BCU-Connector"). The wiki warns never to connect USB and KNX at the same time without a USB isolator; this applies to the UP1 as well. On circuit board V00.03 the programming and reset buttons do not work because of a board error (fixed from V00.04): there switching the mode works only by software (property 251) and the bootloader is reached with BOOTSEL on the Pico. The chip is an NCN51xx; `begin(BcuType::Ncn5120)` tries 19200 and 38400 baud, which fits (the wiki names NCN5130, also NCN5121 and NCN5120, 19200 8E1). The firmware for this board has only been built, not tried on a device.

The stored address and the USB mode are kept when flashing (small file system below the old sector, [Network.md](Network.md) "Storage"); an address from the old sector is adopted once.

**No galvanic isolation:** USB connects PC and KNX bus conductively. Only with a USB isolator or a laptop on battery.

## Button and LED

| | |
|---|---|
| short press (under 2 s) | programming mode on/off |
| 2 to 4 s | nothing |
| **hold 4 to 10 s and release** | **switch USB mode (HID <-> network), the device restarts**; from 4 s the LED blinks fast: releasing now counts |
| over 10 s up to 15 s | nothing |
| 15 s | bootloader |
| LED on | programming mode |
| LED blinks twice | no computer |
| LED blinks once | no bus |
| LED flashes | telegram |

The same works by software with property 251 ([Network.md](Network.md)).
