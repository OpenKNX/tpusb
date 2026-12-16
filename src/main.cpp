// Firmware for the RP2040: connects USB, flash, button and LED to the UsbServer. All the actual logic lives there.
#ifdef ARDUINO_ARCH_RP2040

#include <Arduino.h>
#include <hardware/flash.h>
#include <hardware/watchdog.h>
#include <pico/unique_id.h>

#include <new>

#include "TPUsb/ButtonGesture.h"
#include "TPUsb/Config.h"
#include "TPUsb/DeviceIdentity.h"
#include "TPUsb/FlashSettings.h"
#include "TPUsb/Network/IpServer.h"
#include "TPUsb/Network/NetStack.h"
#include "TPUart/Interface/RP2040.h"
#include "TPUsb/UsbPort.h"
#include "TPUsb/Hid/UsbServer.h"

// ==== Name and identifier ====
//
// Everything the device reports itself as is set here, or as build flag (-D TPUSB_...) in platformio.local.ini.
//
// ATTENTION, USB IDENTIFIER AND ETS:
//  - ETS does NOT know 7660:1000 (HID) and 7660:1001 (network). Internal use only: the owner of VID 7660 cannot be
//    established publicly (the ETS list names the KNX Association, usb.ids has no entry), so not for a
//    product. For ETS to show the HID interface, its list C:\ProgramData\KNX\Falcon\knx_interfaces.xml must be extended
//    once on every PC:
//        powershell -ExecutionPolicy Bypass -File tools\register-ets-interface.ps1
//    then restart ETS. Network mode does not need this: ETS finds the interface through the IP search.
//  - Or, without touching ETS, take an identifier that is already in the list: 7660:0002 (ETS shows "KNX RF - USB
//    Interface") or one from another manufacturer, e.g. 16D0:0491 with KNX manufacturer code 0083 (ETS shows
//    "MDT KNX_USB_Interface"). Foreign identifiers only for your own tests, never pass them on.
//  - ETS always shows the name from its list, not the USB string.
// Details: docs/agents/Build.md "Name in ETS".

// USB identifier of the HID mode.
#ifndef TPUSB_VID
    #define TPUSB_VID 0x7660
#endif
#ifndef TPUSB_PID
    #define TPUSB_PID 0x1000
#endif

// USB strings as the operating system shows them, at most 32 characters.
#ifndef TPUSB_USB_MANUFACTURER
    #define TPUSB_USB_MANUFACTURER "OpenKNX"
#endif
#ifndef TPUSB_USB_PRODUCT
    #define TPUSB_USB_PRODUCT "OpenKNX USB Interface"
#endif

// KNX manufacturer code
#ifndef TPUSB_MANUFACTURER
    #define TPUSB_MANUFACTURER 0x00FA
#endif

// ---- Network mode (USB network card, KNXnet/IP) ----

// Own USB PID so that Windows does not pick the remembered driver of the HID mode (vendor ID as above).
#ifndef TPUSB_NET_PID
    #define TPUSB_NET_PID 0x1001
#endif
// Name of the network card in Windows: USB manufacturer, space, this text (so the default is "OpenKNX USB Interface"). At most
// 32 characters.
#ifndef TPUSB_NET_ADAPTER
    #define TPUSB_NET_ADAPTER "USB Interface"
#endif
#ifndef TPUSB_NET_USB_PRODUCT
    #define TPUSB_NET_USB_PRODUCT "OpenKNX USB Network"
#endif

// Name under which ETS shows the interface in the IP search, at most 30 characters. Can be set independently of the name of the card (TPUSB_NET_ADAPTER).
#ifndef TPUSB_NET_NAME
    #define TPUSB_NET_NAME "OpenKNX USB Interface"
#endif

static constexpr TPUsb::DeviceIdentity IDENTITY = {
    TPUSB_VID,
    TPUSB_PID,
    TPUSB_USB_MANUFACTURER,
    TPUSB_USB_PRODUCT,
    TPUSB_MANUFACTURER,
    TPUsb::UNASSIGNED_ADDRESS, // the physical address is assigned by the user, never built in
    {
        TPUSB_NET_PID,
        TPUSB_NET_USB_PRODUCT,
        TPUSB_NET_ADAPTER,
        TPUSB_NET_NAME,
    },
};

// TinyUSB prints no more than this, the rest would silently be dropped.
static_assert(sizeof(TPUSB_USB_MANUFACTURER) <= 33, "TPUSB_USB_MANUFACTURER: at most 32 characters");
static_assert(sizeof(TPUSB_USB_PRODUCT) <= 33, "TPUSB_USB_PRODUCT: at most 32 characters");
static_assert(sizeof(TPUSB_NET_USB_PRODUCT) <= 33, "TPUSB_NET_USB_PRODUCT: at most 32 characters");
static_assert(sizeof(TPUSB_NET_ADAPTER) <= 33, "TPUSB_NET_ADAPTER: at most 32 characters");
static_assert(sizeof(TPUSB_NET_NAME) <= 31, "TPUSB_NET_NAME: at most 30 characters");

// ==== Pins ====

// Pins of the OpenKNX UP1 (OKNXHW_UP1_CONTROLLER2040 in OGM-HardwareConfig, docs/agents/Build.md "Pins"); the envs for other boards
// set them as build flags. The firmware touches only these four; all others remain inputs, as the chip has them after reset.
#ifndef TPUSB_PIN_TX
    #define TPUSB_PIN_TX 0
#endif
#ifndef TPUSB_PIN_RX
    #define TPUSB_PIN_RX 1
#endif
#ifndef TPUSB_PIN_BUTTON
    #define TPUSB_PIN_BUTTON 7
#endif
#ifndef TPUSB_PIN_LED
    #define TPUSB_PIN_LED 6
#endif

extern uint8_t _EEPROM_start; // last sector, reserved by the core for the EEPROM emulation and free here

namespace
{

using namespace TPUsb;
using namespace TPUsb::Hid;
using namespace TPUsb::Network;

// ---- Flash ----

class EepromSector : public FlashSector
{
  private:
    static uint32_t offset() { return (uint32_t)(uintptr_t)&_EEPROM_start - XIP_BASE; }

  public:
    const uint8_t *data() const override { return &_EEPROM_start; }
};

// ---- Device ----

EepromSector legacySector; // read only: an address stored here is adopted once
LittleFsSettings settings;
Trace trace;
Device device(settings, &legacySector);
TPUart::Interface::RP2040 uart(TPUSB_PIN_RX, TPUSB_PIN_TX, uart0);

// Only one part lives per mode, both share the same memory (placement) so that it is allocated only once.
struct NetworkRig
{
    alignas(NetStack) uint8_t _stack[sizeof(NetStack)];
    alignas(IpServer) uint8_t _server[sizeof(IpServer)];
};
constexpr size_t RIG_SIZE = sizeof(UsbServer) > sizeof(NetworkRig) ? sizeof(UsbServer) : sizeof(NetworkRig);
alignas(UsbServer) alignas(NetworkRig) uint8_t rigStorage[RIG_SIZE];
UsbServer *usbServer = nullptr;
NetStack *netStack = nullptr;
IpServer *ipServer = nullptr;
NetworkInfo networkInfo = {};
UsbMode runMode = UsbMode::Hid;

constexpr TpLink::Options LINK_OPTIONS = {TPUSB_ACK_GROUPS != 0};

TpLink &link()
{
    return runMode == UsbMode::Network ? ipServer->link() : usbServer->link();
}

bool hostPresent()
{
    return runMode == UsbMode::Network ? ipServer->present() : usbServer->present();
}

// ---- Watchdog ----

// Second safeguard: if the main loop hangs, the device restarts instead of waiting to be unplugged. The longest
// permitted pause is erasing the flash sector (usually 45 ms, at most about 400 ms), everything else takes
// milliseconds; the deadline allows five times that. The maximum possible would be 8.3 s.
// The first formatting of the file system erases several sectors in a row; FlashSettings feeds the watchdog in between.
constexpr uint32_t WATCHDOG_MS = 2000;
bool restartedByWatchdog = false;

// ---- Button ----

ButtonGesture gesture;

bool buttonPressed()
{
    return digitalRead(TPUSB_PIN_BUTTON) == LOW;
}

// Always from the main loop, never from the TinyUSB callback (see UsbPort::bootloaderRequested). The watchdog runs until
// right before the jump into the bootloader: until then it catches every deadlock, also the one when detaching USB.
void enterBootloader()
{
    device.store().flush();
    UsbPort::detach(); // the computer sees the device go before the bootloader attaches it anew
    for (int i = 0; i < 20; i++)
    {
        rp2040.wdt_reset();
        delay(5);
    }
    watchdog_disable(); // nobody feeds it in the bootloader; from here on only the jump
    rp2040.rebootToBootloader();
}

// Store the mode and restart. The restart is intended, not a crash.
void switchMode(UsbMode mode)
{
    trace.event("switching to %s mode", mode == UsbMode::Network ? "network" : "HID");
    device.setMode(mode);
    device.store().flush();
    watchdog_disable();
    rp2040.reboot();
}

void loopButton()
{
    switch (gesture.update(buttonPressed(), millis()))
    {
        case ButtonGesture::Event::ProgrammingToggle:
            device.setProgrammingMode(!device.programmingMode());
            trace.event(device.programmingMode() ? "programming mode on" : "programming mode off");
            break;
        case ButtonGesture::Event::SwitchMode:
            switchMode(runMode == UsbMode::Network ? UsbMode::Hid : UsbMode::Network);
            break;
        case ButtonGesture::Event::Bootloader:
            enterBootloader();
            break;
        case ButtonGesture::Event::None:
            break;
    }
}

// ---- LED ----

// Programming mode: permanently on. Otherwise every 2 s a short blink without bus, a double blink without computer; with both
// dark, and every telegram flashes. Holding the button for 4 to 10 s shows fast blinking: releasing now switches
// the mode.
void loopLed()
{
    static uint32_t telegrams = 0;
    static uint32_t flashAt = 0;

    uint32_t now = millis();
    if (gesture.releaseNow(now))
    {
        digitalWrite(TPUSB_PIN_LED, (now / 100) % 2 == 0 ? HIGH : LOW);
        return;
    }
    if (link().telegrams() != telegrams)
    {
        telegrams = link().telegrams();
        if (now - flashAt >= 60) flashAt = now;
    }

    uint32_t phase = now % 2000;
    bool on = now - flashAt < 30;
    if (!hostPresent())
        on = phase < 60 || (phase >= 240 && phase < 300);
    else if (!link().connected())
        on = phase < 60;
    digitalWrite(TPUSB_PIN_LED, on || device.programmingMode() ? HIGH : LOW);
}

// ---- Console ----

void loopTrace()
{
#if TPUSB_TRACE
    static char line[Trace::LINE_SIZE];
    static size_t length = 0;
    static bool announced = false;

    // Without an open console the ring stays put.
    if (!UsbPort::consoleOpen()) return;

    // The entry from startup may long have dropped out of the ring.
    if (restartedByWatchdog && !announced) trace.event("restarted by watchdog %lu s ago", (unsigned long)(millis() / 1000));
    announced = true;

    if (length == 0) length = trace.nextLine(line);
    if (length > 0 && UsbPort::print(line, length)) length = 0;
#endif
}

// ---- USB ----

void loopUsb()
{
    static bool suspended = false;
    static uint32_t lost = 0;

    usbServer->hostPresent(UsbPort::mounted());
    bool nowSuspended = UsbPort::suspended();
    if (nowSuspended && !suspended) usbServer->hostSuspended();
    suspended = nowSuspended;

    if (UsbPort::lostReports() != lost)
    {
        lost = UsbPort::lostReports();
        trace.event("input full, reports lost (total %lu)", (unsigned long)lost);
    }
    uint32_t us;
    while (const uint8_t *report = UsbPort::front(us))
    {
        usbServer->receiveReport(report, us);
        UsbPort::pop();
    }

    const uint8_t *report = usbServer->nextReport();
    if (report != nullptr && UsbPort::send(report)) usbServer->reportSent();

    usbServer->loop();
    if (usbServer->bootloaderDue()) enterBootloader();
    if (usbServer->modeSwitchDue()) switchMode(usbServer->requestedMode());
}

// ---- Network ----

void loopNet()
{
    static uint32_t lost = 0;

    ipServer->hostPresent(UsbPort::mounted());
    netStack->setLink(UsbPort::mounted());

    static uint32_t lostReportAt = 0;
    if (UsbPort::netLost() != lost && millis() - lostReportAt >= 1000)
    {
        lost = UsbPort::netLost();
        lostReportAt = millis();
        trace.event("network frames too big, dropped (total %lu)", (unsigned long)lost);
    }
    // Full input ring: report at most once per second, otherwise it would fill the trace.
    static uint32_t stalls = 0;
    static uint32_t stallReportAt = 0;
    if (UsbPort::netStalls() != stalls && millis() - stallReportAt >= 1000)
    {
        stalls = UsbPort::netStalls();
        stallReportAt = millis();
        trace.event("network input full (total %lu)", (unsigned long)stalls);
    }
    size_t length;
    while (const uint8_t *frame = UsbPort::netFront(length))
    {
        netStack->receiveFrame(frame, length);
        UsbPort::netPop();
    }

    netStack->loop();
    if (netStack->address() != networkInfo._address)
    {
        networkInfo._address = netStack->address();
        ipServer->setAddress(networkInfo._address);
    }

    // The device is quiet when there is nothing left to send.
    size_t pending;
    bool idle = netStack->nextFrame(pending) == nullptr;
    ipServer->loop(idle);

    while (const uint8_t *frame = netStack->nextFrame(length))
    {
        if (!UsbPort::netSend(frame, length)) break;
        netStack->frameSent();
    }

    if (ipServer->bootloaderDue()) enterBootloader();
    if (ipServer->modeSwitchDue()) switchMode(ipServer->requestedMode());
}

} // namespace

void setup()
{
    restartedByWatchdog = rp2040.getResetReason() == RP2040::WDT_RESET;

    // Plugged in with the button held: bootloader, before anything else runs.
    pinMode(TPUSB_PIN_BUTTON, INPUT_PULLUP);
    delay(ButtonGesture::DEBOUNCE_MS);
    if (buttonPressed())
    {
        delay(ButtonGesture::DEBOUNCE_MS);
        if (buttonPressed()) rp2040.rebootToBootloader();
    }

    pinMode(TPUSB_PIN_LED, OUTPUT);

    pico_unique_board_id_t id;
    pico_get_unique_board_id(&id);
    device.begin(IDENTITY, id.id + 4);
    runMode = device.mode();

    // The MAC addresses are locally administered (bit 1 of the first octet), derived from the chip identifier.
    static uint8_t deviceMac[6] = {0x02, 0x54, 0x50, 0, 0, 0};
    static uint8_t hostMac[6] = {0x06, 0x54, 0x50, 0, 0, 0};
    for (int i = 0; i < 3; i++)
    {
        deviceMac[3 + i] = id.id[5 + i];
        hostMac[3 + i] = id.id[5 + i];
    }

    trace.event("tpusb %04X:%04X PA %04X %s", IDENTITY._usbVendor, runMode == UsbMode::Network ? IDENTITY._network._usbProduct : IDENTITY._usbProduct,
                device.address(), runMode == UsbMode::Network ? "network" : "HID");
    switch (device.store().loadResult())
    {
        case LoadResult::Migrated: trace.event("address taken over from the old sector"); break;
        case LoadResult::Unreadable: trace.event("stored settings unreadable, defaults in use"); break;
        case LoadResult::Unavailable: trace.event("no file system, nothing is stored"); break;
        default: break;
    }
    if (restartedByWatchdog) trace.event("restarted by watchdog");

    if (runMode == UsbMode::Network)
    {
        // No address yet: NetStack finds one as soon as the computer is there (loopNet).
        KnxIpConfig knx = {0, AutoIp::MASK, 3671, {}, IDENTITY._network._name};
        networkInfo = {0, AutoIp::MASK, {}, IDENTITY._network._name};
        for (int i = 0; i < 6; i++) networkInfo._mac[i] = knx._mac[i] = deviceMac[i];
        device.setNetwork(&networkInfo);

        netStack = new (&reinterpret_cast<NetworkRig *>(rigStorage)->_stack) NetStack(deviceMac, trace);
        ipServer = new (&reinterpret_cast<NetworkRig *>(rigStorage)->_server) IpServer(uart, device, trace, LINK_OPTIONS, *netStack, knx);
        netStack->setReceiver(&ipServer->receiver(), knx._port);
        UsbPort::begin(IDENTITY, runMode, hostMac);
        ipServer->begin();
    }
    else
    {
        usbServer = new (rigStorage) UsbServer(uart, device, trace, LINK_OPTIONS);
        UsbPort::begin(IDENTITY, runMode, hostMac);
        usbServer->begin();
    }
    rp2040.wdt_begin(WATCHDOG_MS);
}

void loop()
{
    rp2040.wdt_reset();
    if (runMode == UsbMode::Network)
        loopNet();
    else
        loopUsb();
    if (UsbPort::bootloaderRequested()) enterBootloader(); // 1200 baud on the console
    loopButton();
    loopLed();
    loopTrace();
}

#endif // ARDUINO_ARCH_RP2040
