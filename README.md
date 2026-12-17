# tpusb - KNX USB interface for OpenKNX hardware

tpusb turns an OpenKNX board with an RP2040, such as the UP1, into a KNX interface for your computer. It is meant as a real counterpart for testing programs that talk to KNX interfaces, such as ETS.

> **Warning: no galvanic isolation.** On every supported board, USB connects your computer and the KNX bus electrically. Always use a USB isolator. The only alternative is a laptop running on battery with nothing else plugged into it.

## What it is

Your computer sees the device in one of two ways. You choose which one (see "Switching the mode"):

- **USB interface:** a normal KNX USB interface. Programs open it like any other KNX USB interface.
- **IP interface:** a USB network card with its own small network. The device offers a KNXnet/IP interface on it, which ETS finds through its IP search.

**What it can do:** send and receive telegrams, show all bus traffic in the bus monitor, and assign its own physical address.

**What it cannot do:** it is no KNX device with an application of its own. It does not support the older EMI1/EMI2 interfaces, KNX Data Secure, KNX IP Secure, routing, or TCP connections.

## Supported hardware

- **OpenKNX UP1**
- **OpenKNX PiPico-BCU-Connector** (Raspberry Pi Pico with NanoBCU or MicroBCU). It has only been built so far and not tried on a device. The buttons do not work on circuit board V00.03 (fixed from V00.04); there the mode is switched from the computer (see "Switching the mode") and the bootloader is reached with BOOTSEL on the Pico.

## Installing the firmware

Download the zip from the [releases](https://github.com/OpenKNX/tpusb/releases) and unpack it. If you want to build the firmware yourself, see `docs/agents/Build.md`.

1. Connect the device:
   - **First installation:** hold the BOOTSEL button of the board while plugging in the USB cable.
   - **tpusb is already installed:** just plug it in. In IP mode hold the programming button while plugging in.
2. Open the folder `Firmware` and in it the folder with the name of your device.
3. Right-click `USB-Upload-Firmware.ps1` and choose "Run with PowerShell". The device restarts by itself.

Without the script: in the bootloader the board appears as drive `RPI-RP2`; copy the `.uf2` file to it. The bootloader also starts when you hold the programming button for 15 seconds during operation.

The firmware sends onto the bus. Before using it, make sure the physical address fits your line and is not used by another device (see "Physical address").

The mode and the physical address are kept when you flash a new firmware.

## Switching the mode

Hold the programming button for **4 to 10 seconds** and let go. From 4 seconds on the LED blinks fast: this is the moment to let go. The device stores the new mode and restarts. The same gesture switches back.

On Windows this also works from the computer, without the button. Close ETS beforehand and open PowerShell in the folder of the download:

```
powershell -ExecutionPolicy Bypass -File data\mode.ps1 network
powershell -ExecutionPolicy Bypass -File data\mode.ps1 hid -Ip <address of the device>
```

The first line switches to the IP interface, the second one back. ETS shows the address in its IP search.

## Button and LED

| Button | What happens |
|---|---|
| short press (under 2 s) | programming mode on or off |
| 2 to 4 s | nothing |
| 4 to 10 s, then let go | switch between USB interface and IP interface (the LED blinks fast) |
| 10 to 15 s | nothing |
| 15 s | bootloader (the device appears as a drive for flashing) |
| plugging in with the button held | bootloader |

| LED | Meaning |
|---|---|
| on | programming mode |
| blinks twice | no computer connected |
| blinks once | no bus connected |
| flashes briefly | a telegram was sent or received |

## Using it with ETS

**USB interface:** ETS only lists interfaces it knows. Once per PC right-click `add-interface-to-ets.ps1` from the download, choose "Run with PowerShell" and restart ETS. Afterwards the interface appears as "OpenKNX USB Interface" in the connections.

**IP interface:** nothing has to be registered. Select the network card of the device as network adapter in ETS; the interface appears in the IP search as "OpenKNX USB Interface".

## The network (IP interface)

| | |
|---|---|
| device | 169.254.x.y, chosen by itself (AutoIP); different for every device and normally always the same |
| your computer | 169.254.x.y, chosen by itself |
| gateway, DNS | none |

You do not have to set anything: leave the network card on "obtain an IP address automatically". After plugging in it can take up to about a minute until your computer has chosen its address; only then does ETS find the interface. On Linux the card may have to be set to "link-local only".

Your computer gets no gateway and no DNS server from the device. Your internet connection and all other networks stay untouched.

## Physical address

As delivered the device has no physical address of its own (it shows 15.15.255, like every KNX device that has not been programmed yet). **Assign one before you use it; it has to fit your line and must not be used by another device.**

You need neither an ETS product file (`.knxprod`) nor a project for this. The address is a setting of the interface itself:

1. Switch the device to USB interface mode (see "Switching the mode").
2. In ETS open the connections and select "OpenKNX USB Interface" (if it is missing, see "Using it with ETS").
3. Enter the individual address in the settings of the interface.

This does not need the programming button. The new address applies immediately and in both modes. Wait a few seconds before you unplug the device; after that the address is stored for good.

The device can also be addressed over the bus with the programming button, like any other KNX device (short press, the LED lights up). ETS only does this for devices in a project, and there is no product file for tpusb, so this way is meant for other programs.

## If something does not work

- **ETS does not list the USB interface:** run the registration script once (see "Using it with ETS") and restart ETS.
- **ETS does not find the IP interface:** check that the right network card is selected in ETS and that the device is in IP mode (switch the mode if unsure). After plugging in wait about a minute (see "The network").
- **Nothing happens at all:** watch the LED (see above): "blinks twice" means the computer sees no connection, "blinks once" means no bus.
- **The firmware cannot be installed:** use BOOTSEL as for the first installation; it always works.

## Licence

The source code of tpusb is under the **EUPL-1.2** ([LICENSE](LICENSE)). The finished firmware contains the library tpuart, which is under the GPLv3. The EUPL-1.2 names the GPL v3 as a compatible licence, so the finished firmware is passed on under the **GPLv3**. Details: `docs/agents/Build.md`.

KNX and ETS are trademarks of the KNX Association. OpenKNX is independent of the KNX Association.

## For developers

Building, tests and structure: [AGENTS.md](AGENTS.md).
