# Changes

## 1.0.0: unreleased

* New: KNX USB interface for the OpenKNX UP1: the device appears as an HID interface (cEMI) and connects a computer to the KNX TP bus. Sending and receiving telegrams up to 254 octets of APDU, bus monitor, and assignment of the physical address (none as delivered, i.e. 15.15.255; stored permanently).
* New: A second USB mode: the same firmware can appear as a USB network card with its own mini network and a KNXnet/IP interface (search, tunnel, bus monitor, device management) that ETS finds through the IP search without any entry. Device and computer choose their addresses themselves (AutoIP, 169.254.x.y), nothing has to be set; there is no gateway and no DNS, so the internet connection of the computer stays untouched.
* New: Switching between the two modes with the programming button (hold 4 to 10 s and release; the LED blinks fast from 4 s). The mode is stored and kept when flashing again.
* New: A build for the OpenKNX PiPico-BCU-Connector besides the OpenKNX UP1; it differs only in the pins. It has only been built so far, not tried on a device.
* New: A script that registers the interface in the list of KNX USB interfaces of ETS (`tools\register-ets-interface.ps1`).
* New: Scripts for Windows that switch the mode (`tools\mode.ps1`) and start the bootloader (`tools\bootloader.ps1`) without the button, over USB and over IP.
* New: An optional trace of all USB messages on a serial console (debug builds).
* Note: Not released yet and no ready-made downloads; the firmware has to be built (`docs/agents/Build.md`).
* Note: The USB identifier 7660:1000 (HID) and 7660:1001 (network) is meant for internal use and tests, not for products.
* Note: There is no galvanic isolation between the USB port and the KNX bus.
* Note: The source code is under the EUPL-1.2; the finished firmware contains tpuart (GPLv3) and is passed on under the GPLv3.
