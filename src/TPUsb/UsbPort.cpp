#ifdef ARDUINO_ARCH_RP2040

#include "TPUsb/UsbPort.h"

#include <Adafruit_TinyUSB.h>
#include <Arduino.h>
#include <class/net/ncm.h> // NTB sizes (CFG_TUD_NCM_*)
#include <hardware/watchdog.h>
#include <pico/bootrom.h>
#include <pico/mutex.h>
#include <string.h>

#include "TPUsb/Config.h"
#include "TPUsb/Hid/HidFrame.h"
#include "TPUsb/Network/NetRing.h"

extern mutex_t __usb_mutex; // Adafruit_TinyUSB_rp2040.cpp

// The core calls yield() after every loop(). Its version (weakly bound) sends off the serial interface in the process,
// without holding the lock: the same deadlock as below, just without our doing. print() sends off itself, here
// the USB clock remains; if someone currently holds the lock, it does nothing.
extern "C" void yield()
{
    TinyUSB_Device_Task();
}

// Replaces TinyUSB_Port_EnterDFU() (--wrap in platformio.ini): this is how TinyUSB starts the bootloader when the serial
// interface is opened and closed at 1200 baud. The call comes from tud_task(), i.e. from the interrupt or
// under __usb_mutex. Jumping there itself (and switching off the watchdog before) hung the device: a jump that
// does not get through holds the lock forever, the main loop waits in UsbLock, and nobody restarts it. Observed
// in network mode (opening the COM port fails afterwards, the device stays attached); the exact reason why the jump
// did not get through there is not documented (ASSUMPTION: it is not reached in interrupt context with NCM running). Therefore
// the callback only sets a flag; main.cpp jumps from the main loop (enterBootloader()), with the watchdog active until
// right before.
volatile bool bootloaderWanted = false;
extern "C" void __wrap__Z21TinyUSB_Port_EnterDFUv()
{
    bootloaderWanted = true;
}

// NTB parameters for Windows (GET_NTB_PARAMETERS, NCM 1.0 Tab. 6-3).
//
// Failure symptom: Windows reports code 10 for the network card (status 0xC0000483, STATUS_DEVICE_HARDWARE_ERROR). Cause:
// UsbNcm.sys checks since Windows update KB5124008 wNdpOutDivisor >= 4 (power of two, at most dwNtbOutMaxSize) as well as
// wNdpOutAlignment >= 4 and remainder < divisor. TinyUSB (class/net/ncm_device.c, ntb_parameters) reports both divisors
// as 1. Fixed upstream in hathach/tinyusb PR 3914 (both 4). As long as the core does not contain that yet, we answer
// the request ourselves: --wrap=netd_control_xfer_cb in platformio.ini (usbd.c calls the driver through its table from another
// translation unit, which is why the wrap takes effect). All other requests go unchanged to the library.
// If the wrap becomes unnecessary with a newer core, scripts/check_usb_lock.py aborts the build; then remove this part and the
// --wrap.
//
// The divisors 4 match what the library sends: every datagram begins at a multiple of 4
// (header 12 + NDP 8 + 4 per entry, then size + XMIT_ALIGN_OFFSET).
namespace
{

struct NtbParameters
{
    uint16_t _length;
    uint16_t _formats;
    uint32_t _inMaxSize;
    uint16_t _inDivisor;
    uint16_t _inRemainder;
    uint16_t _inAlignment;
    uint16_t _reserved;
    uint32_t _outMaxSize;
    uint16_t _outDivisor;
    uint16_t _outRemainder;
    uint16_t _outAlignment;
    uint16_t _outMaxDatagrams;
} __attribute__((packed, aligned(4)));

const NtbParameters NTB_PARAMETERS = {
    sizeof(NtbParameters), 0x0001, CFG_TUD_NCM_IN_NTB_MAX_SIZE, 4, 0, 4, 0, CFG_TUD_NCM_OUT_NTB_MAX_SIZE, 4, 0, 4, CFG_TUD_NCM_OUT_MAX_DATAGRAMS_PER_NTB,
};
constexpr uint8_t NCM_GET_NTB_PARAMETERS_REQUEST = 0x80;

} // namespace

extern "C" bool __real_netd_control_xfer_cb(uint8_t rhport, uint8_t stage, tusb_control_request_t const *request);

extern "C" bool __wrap_netd_control_xfer_cb(uint8_t rhport, uint8_t stage, tusb_control_request_t const *request)
{
    if (stage == CONTROL_STAGE_SETUP && request->bmRequestType_bit.type == TUSB_REQ_TYPE_CLASS && request->bmRequestType_bit.direction == TUSB_DIR_IN &&
        request->bRequest == NCM_GET_NTB_PARAMETERS_REQUEST)
        return tud_control_xfer(rhport, request, const_cast<NtbParameters *>(&NTB_PARAMETERS), sizeof(NTB_PARAMETERS));
    return __real_netd_control_xfer_cb(rhport, stage, request);
}

namespace
{

using namespace TPUsb;
using namespace TPUsb::Hid;
using TPUsb::Network::NetRing;

// Lock around every call of TinyUSB from the main context.
//
// tud_task() runs in an interrupt and skips itself only if __usb_mutex is taken. Without it, it can interrupt a
// call of the main context in the middle while that holds the inner lock of TinyUSB (tu_edpt_claim(),
// one for all endpoints) - and then waits forever for it on the same core.
//
// What arrives during the lock stays pending, so a pass follows right after. Nothing long under the lock
// and nothing that waits.
class UsbLock
{
  public:
    UsbLock() { mutex_enter_blocking(&__usb_mutex); }
    ~UsbLock()
    {
        mutex_exit(&__usb_mutex);
        TinyUSB_Device_Task();
    }
    UsbLock(const UsbLock &) = delete;
    UsbLock &operator=(const UsbLock &) = delete;
};

// Report descriptor: one input and one output report each with report ID 01h and 63 octets, manufacturer-specific
// usage page (09_03 §3.4.1).
const uint8_t REPORT_DESCRIPTOR[] = {
    0x06, 0xA0, 0xFF, // Usage Page (manufacturer-specific FFA0h)
    0x09, 0x01,       // Usage 1
    0xA1, 0x01,       // Collection (Application)
    0x85, REPORT_ID,  //   Report ID
    0x15, 0x00,       //   Logical Minimum 0
    0x26, 0xFF, 0x00, //   Logical Maximum 255
    0x75, 0x08,       //   Report Size 8
    0x95, 0x3F,       //   Report Count 63
    0x09, 0x02,       //   Usage 2
    0x81, 0x02,       //   Input (Data, Variable, Absolute)
    0x09, 0x03,       //   Usage 3
    0x91, 0x02,       //   Output (Data, Variable, Absolute)
    0xC0,             // End Collection
};

Adafruit_USBD_HID hid(REPORT_DESCRIPTOR, sizeof(REPORT_DESCRIPTOR), HID_ITF_PROTOCOL_NONE, 1, true);

// ---- Network: CDC-NCM ----

// The interface of the USB network card (CDC network control model, driver "usbncm" from Windows 11). Attaching is done by
// the NCM class of TinyUSB (class/net/ncm_device.c, with CFG_TUD_NCM=1 from platformio.ini); here only the
// descriptor. The connection to the IP part is a ring of Ethernet frames, like the ring of reports with HID.
class NcmInterface : public Adafruit_USBD_Interface
{
  public:
    uint8_t _macString = 0;

    uint16_t getInterfaceDescriptor(uint8_t, uint8_t *buf, uint16_t bufsize) override
    {
        uint8_t itfnum = 0, epNotif = 0, epIn = 0, epOut = 0;
        if (buf)
        {
            itfnum = TinyUSBDevice.allocInterface(2);
            epNotif = TinyUSBDevice.allocEndpoint(TUSB_DIR_IN);
            epIn = TinyUSBDevice.allocEndpoint(TUSB_DIR_IN);
            epOut = TinyUSBDevice.allocEndpoint(TUSB_DIR_OUT);
        }
        const uint8_t desc[] = {TUD_CDC_NCM_DESCRIPTOR(itfnum, _strid, _macString, epNotif, 64, epOut, epIn, CFG_TUD_NET_ENDPOINT_SIZE, CFG_TUD_NET_MTU)};
        if (buf)
        {
            if (bufsize < sizeof(desc)) return 0;
            memcpy(buf, desc, sizeof(desc));
        }
        return sizeof(desc);
    }
};

NcmInterface ncm;
char macText[13]; // must remain valid: TinyUSB reads the string only on request of the computer

// Frames from the computer (NetRing.h)
NetRing netRing;

// Reports from the computer. Written from tud_task(), i.e. from the interrupt or from TinyUSB_Device_Task() in the
// main context - never from both at once, because both hold __usb_mutex. Read only in the main context. So it
// stays with one writer and one reader.
constexpr uint32_t INPUT_REPORTS = 64;
struct InputReport
{
    uint32_t _us;
    uint8_t _data[REPORT_SIZE];
};
InputReport input[INPUT_REPORTS];
volatile uint32_t inputHead = 0; // only the writer changes it
volatile uint32_t inputTail = 0; // only the reader changes it
volatile uint32_t inputLost = 0;

void onSetReport(uint8_t reportId, hid_report_type_t, uint8_t const *buffer, uint16_t length)
{
    if (inputHead - inputTail >= INPUT_REPORTS)
    {
        inputLost = inputLost + 1;
        return;
    }

    // From the interrupt endpoint the report ID is in the buffer, from SET_REPORT over EP0 it comes separately.
    InputReport &report = input[inputHead % INPUT_REPORTS];
    size_t offset = reportId != 0 ? 1 : 0;
    memset(report._data, 0, REPORT_SIZE);
    if (offset) report._data[0] = reportId;
    memcpy(report._data + offset, buffer, length < REPORT_SIZE - offset ? length : REPORT_SIZE - offset);
    report._us = micros();

    __dmb();
    inputHead = inputHead + 1;
}

uint16_t onGetReport(uint8_t, hid_report_type_t, uint8_t *, uint16_t)
{
    return 0;
}

} // namespace

// Callbacks of the NCM class (net_device.h). The frame is valid only during the call, so it is copied. NetRing calls after
// every frame tud_network_recv_renew() so that the class keeps emptying the NTB (nested, the library catches it);
// false: ring full, the class holds the frame back until netFront() kicks it again.
extern "C" bool tud_network_recv_cb(const uint8_t *src, uint16_t size)
{
    return netRing.receive(src, size, tud_network_recv_renew);
}

// From tud_network_xmit(): ref is the frame, arg its length.
extern "C" uint16_t tud_network_xmit_cb(uint8_t *dst, void *ref, uint16_t arg)
{
    memcpy(dst, ref, arg);
    return arg;
}

namespace TPUsb
{

void UsbPort::begin(const DeviceIdentity &identity, UsbMode mode, const uint8_t *mac)
{
    const bool network = mode == UsbMode::Network;
    // The core has already attached USB, with a serial interface. Take off the bus, rebuild, attach anew.
    {
        UsbLock lock;
        TinyUSBDevice.detach();
#if !TPUSB_TRACE
        TinyUSBDevice.clearConfiguration(); // only HID or only network
#endif
        TinyUSBDevice.setManufacturerDescriptor(identity._usbManufacturerText);
        // The USB serial number comes from the flash ID without a default.

        if (network)
        {
            // Own identifier so that Windows does not pick the remembered driver of the HID mode.
            TinyUSBDevice.setID(identity._usbVendor, identity._network._usbProduct);
            TinyUSBDevice.setProductDescriptor(identity._network._usbProductText);

            // clearConfiguration() resets the device class. With the interface association of the NCM the
            // computer requires "Miscellaneous / Common / IAD" (USB IAD ECN); the pointer points to the descriptor in TinyUSBDevice.
            auto *device = const_cast<tusb_desc_device_t *>(reinterpret_cast<const tusb_desc_device_t *>(tud_descriptor_device_cb()));
            device->bDeviceClass = TUSB_CLASS_MISC;
            device->bDeviceSubClass = MISC_SUBCLASS_COMMON;
            device->bDeviceProtocol = MISC_PROTOCOL_IAD;

            static const char hexDigits[] = "0123456789ABCDEF";
            for (int i = 0; i < 6; i++)
            {
                macText[2 * i] = hexDigits[mac[i] >> 4];
                macText[2 * i + 1] = hexDigits[mac[i] & 0x0F];
            }
            macText[12] = '\0';
            ncm.setStringDescriptor(identity._network._adapterText);
            ncm._macString = TinyUSBDevice.addStringDescriptor(macText);
            TinyUSBDevice.addInterface(ncm);
        }
        else
        {
            TinyUSBDevice.setID(identity._usbVendor, identity._usbProduct);
            TinyUSBDevice.setProductDescriptor(identity._usbProductText);
            hid.setReportCallback(onGetReport, onSetReport);
            hid.begin();
        }
    }
    delay(20); // detached long enough for the computer to notice

    UsbLock lock;
    TinyUSBDevice.attach();
}

bool UsbPort::mounted()
{
    UsbLock lock;
    return TinyUSBDevice.mounted();
}

bool UsbPort::suspended()
{
    UsbLock lock;
    return TinyUSBDevice.suspended();
}

const uint8_t *UsbPort::front(uint32_t &us)
{
    if (inputTail == inputHead) return nullptr;
    __dmb();
    const InputReport &report = input[inputTail % INPUT_REPORTS];
    us = report._us;
    return report._data;
}

void UsbPort::pop()
{
    __dmb(); // first finished reading, then free
    inputTail = inputTail + 1;
}

uint32_t UsbPort::lostReports()
{
    return inputLost;
}

bool UsbPort::bootloaderRequested()
{
    return bootloaderWanted;
}

void UsbPort::detach()
{
    UsbLock lock;
    TinyUSBDevice.detach();
}

// ---- Network ----

const uint8_t *UsbPort::netFront(size_t &length)
{
    // If the class held back a frame because of the full ring and there is room again, it offers it (and the rest
    // of the NTB) once more. Here and not only when taking it out, so that even a collision with the callback
    // deadlocks nothing.
    if (netRing.resumeNeeded())
    {
        UsbLock lock;
        tud_network_recv_renew();
    }
    return netRing.front(length);
}

void UsbPort::netPop()
{
    netRing.pop();
}

uint32_t UsbPort::netLost()
{
    return netRing.swallowed();
}

uint32_t UsbPort::netStalls()
{
    return netRing.stalls();
}

// tud_network_xmit() copies the frame immediately into the send buffer (tud_network_xmit_cb).
bool UsbPort::netSend(const uint8_t *frame, size_t length)
{
    UsbLock lock;
    if (!tud_ready() || !tud_network_can_xmit((uint16_t)length)) return false;
    tud_network_xmit(const_cast<uint8_t *>(frame), (uint16_t)length);
    return true;
}

bool UsbPort::send(const uint8_t *report)
{
    UsbLock lock;
    return hid.ready() && hid.sendReport(REPORT_ID, report + 1, REPORT_SIZE - 1);
}

#if TPUSB_TRACE

bool UsbPort::consoleOpen()
{
    UsbLock lock;
    return Serial.dtr(); // not "if (Serial)": that calls yield()
}

// write() keeps spinning with yield() when the buffer is full, under the lock it would never get out. Therefore only what surely fits.
bool UsbPort::print(const char *text, size_t length)
{
    UsbLock lock;
    if (!Serial.dtr() || (size_t)Serial.availableForWrite() < length) return false;
    Serial.write(reinterpret_cast<const uint8_t *>(text), length);
    Serial.flush();
    return true;
}

#else

bool UsbPort::consoleOpen()
{
    return false;
}

bool UsbPort::print(const char *, size_t)
{
    return false;
}

#endif

} // namespace TPUsb

#endif // ARDUINO_ARCH_RP2040
