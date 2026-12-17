tpusb - KNX USB interface for OpenKNX hardware
==============================================

WARNING: USB connects your computer and the KNX bus electrically. Always use a USB isolator, or a laptop running on
battery with nothing else plugged into it.

First unpack the whole zip into a folder (Windows 10/11).

1. Install the firmware
   - Open the folder "Firmware" and in it the folder with the name of your device.
   - New device: hold the BOOTSEL button of the board while plugging in the USB cable.
     tpusb is already on it: just plug it in. If it is in IP mode, hold its programming button while plugging in.
   - Right-click "USB-Upload-Firmware.ps1" and choose "Run with PowerShell".
   Or without the script: copy the .uf2 file to the drive RPI-RP2.

2. Make the interface known to ETS
   - Start ETS6 once and close it again.
   - Right-click "add-interface-to-ets.ps1" and choose "Run with PowerShell".
   - Start ETS6. The interface appears as "OpenKNX USB Interface".
   This is needed only once per computer, and not at all for the IP mode.

3. Assign a physical address
   The firmware sends onto the bus. In the settings of the interface in ETS enter an address that fits your line and is
   not used by another device. No product file (.knxprod) is needed.

Switching between USB interface and IP interface: hold the programming button for 4 to 10 seconds and let go.

Everything else: https://github.com/OpenKNX/tpusb

The firmware is passed on under the GPLv3, the source code of tpusb is under the EUPL-1.2 (file LICENSE).
