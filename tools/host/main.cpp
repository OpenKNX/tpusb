// The device as a PC program: the same firmware (without main.cpp) on the chip emulator of the TPUART library, no USB.
// HID reports run as hex lines over stdin and stdout. Call and lines: usage().
#ifndef ARDUINO_ARCH_RP2040

#include <Arduino.h>
#include <atomic>
#include <deque>
#include <mutex>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <thread>

#include "TPUart/Emulator/Bus/Local.h"
#include "TPUart/Emulator/Bus/Tcp.h"
#include "TPUart/Emulator/Ncn5120.h"
#include "TPUart/Interface/Emulator.h"
#include "TPUsb/Network/IpServer.h"
#include "TPUsb/Hid/UsbServer.h"

#ifdef _WIN32
    #include <winsock2.h>
    #include <ws2tcpip.h>
#else
    #include <arpa/inet.h>
    #include <fcntl.h>
    #include <sys/socket.h>
    #include <unistd.h>
#endif

using namespace TPUsb;
using namespace TPUsb::Hid;
using namespace TPUsb::Network;

namespace
{

void usage()
{
    fputs("host [--virtual <ip>:<port>] [--address <a.b.c>] [--trace] [--knxip <port>]\n"
          "  --knxip: KNXnet/IP over UDP on 127.0.0.1:<port> (loopback only) instead of HID; the other lines (BUS, VOLT, ACK, PROG) work as before\n"
          "  without --virtual: a line inside the program, an imaginary device acknowledges everything\n"
          "stdin   H <hex>     report from the host (64 octets, shorter ones are padded with 00)\n"
          "        BUS <hex>   telegram of another device, including check octet (internal line only)\n"
          "        VOLT 0|1    bus voltage (internal line only)\n"
          "        ACK 0|1     acknowledge of the imaginary device (internal line only)\n"
          "        PROG 0|1    programming mode\n"
          "stdout  READY       bus connected\n"
          "        D <hex>     report to the host\n"
          "        TP <hex>    telegram sent by the device (internal line only)\n"
          "        BOOTLOADER  the device would start its bootloader now; the program ends\n"
          "        MODE 0|1    the device would restart in HID (0) or network (1) mode now; the program ends\n"
          "stderr  trace, with --trace\n",
          stderr);
    exit(2);
}

// Identifier only for this program; that of the firmware is in src/main.cpp.
constexpr DeviceIdentity TEST_IDENTITY = {0x0000, 0x0000, "test", "test", 0x00FA, 0x10E6};

// Storage in memory; at the next start the defaults apply again.
class RamFlash : public SettingsFile
{
  private:
    uint8_t _data[MAX];
    size_t _length = 0;
    bool _written = false;

  public:
    Read read(uint8_t *data, size_t capacity, size_t &length) override
    {
        length = 0;
        if (!_written) return Read::Missing;
        length = _length < capacity ? _length : capacity;
        memcpy(data, _data, length);
        return Read::Ok;
    }
    bool write(const uint8_t *data, size_t length) override
    {
        if (length > MAX) return false;
        memcpy(_data, data, length);
        _length = length;
        _written = true;
        return true;
    }
};

// UDP port on 127.0.0.1 for KNXnet/IP operation. Only the loopback address: bound there, and sent
// only there; everything else is rejected by sendUdp.
class LoopbackSocket : public UdpOutput
{
  private:
#ifdef _WIN32
    using Handle = SOCKET;
    static constexpr Handle INVALID = INVALID_SOCKET;
#else
    using Handle = int;
    static constexpr Handle INVALID = -1;
#endif
    Handle _socket = INVALID;
    uint16_t _port = 0;

  public:
    static constexpr uint32_t ADDRESS = ipv4(127, 0, 0, 1);

    bool open(uint16_t port)
    {
#ifdef _WIN32
        WSADATA data;
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return false;
#endif
        _socket = socket(AF_INET, SOCK_DGRAM, 0);
        if (_socket == INVALID) return false;
        sockaddr_in address = {};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(ADDRESS);
        address.sin_port = htons(port);
        if (bind(_socket, (sockaddr *)&address, sizeof(address)) != 0) return false;
#ifdef _WIN32
        u_long nonBlocking = 1;
        ioctlsocket(_socket, FIONBIO, &nonBlocking);
#else
        fcntl(_socket, F_SETFL, fcntl(_socket, F_GETFL, 0) | O_NONBLOCK);
#endif
        _port = port;
        return true;
    }

    void close()
    {
        if (_socket == INVALID) return;
#ifdef _WIN32
        closesocket(_socket);
        WSACleanup();
#else
        ::close(_socket);
#endif
        _socket = INVALID;
    }

    // A datagram, if there is one; it goes to the receiver.
    void poll(UdpReceiver &receiver)
    {
        uint8_t data[1500];
        sockaddr_in from = {};
        socklen_t size = sizeof(from);
        int length = (int)recvfrom(_socket, (char *)data, sizeof(data), 0, (sockaddr *)&from, &size);
        if (length <= 0) return;
        receiver.udpReceived(ntohl(from.sin_addr.s_addr), ntohs(from.sin_port), ADDRESS, data, (size_t)length);
    }

    bool sendUdp(uint32_t destinationAddress, uint16_t destinationPort, uint16_t sourcePort, const uint8_t *data, size_t length) override
    {
        (void)sourcePort;
        if ((destinationAddress >> 24) != 127 || _socket == INVALID) return false; // never out of the computer
        sockaddr_in to = {};
        to.sin_family = AF_INET;
        to.sin_addr.s_addr = htonl(destinationAddress);
        to.sin_port = htons(destinationPort);
        return sendto(_socket, (const char *)data, (int)length, 0, (sockaddr *)&to, sizeof(to)) == (int)length;
    }
};

std::mutex inputMutex;
std::deque<std::string> inputLines;
std::atomic<bool> inputEnded{false};

void readInput()
{
    char line[2048];
    while (fgets(line, sizeof(line), stdin) != nullptr)
    {
        std::lock_guard<std::mutex> lock(inputMutex);
        inputLines.push_back(line);
    }
    inputEnded = true;
}

bool nextInput(std::string &line)
{
    std::lock_guard<std::mutex> lock(inputMutex);
    if (inputLines.empty()) return false;
    line = std::move(inputLines.front());
    inputLines.pop_front();
    return true;
}

size_t parseHex(const char *text, uint8_t *out, size_t size)
{
    unsigned value;
    int used;
    size_t length = 0;
    while (length < size && sscanf(text, " %2x%n", &value, &used) == 1)
    {
        out[length++] = (uint8_t)value;
        text += used;
    }
    return length;
}

void print(const char *kind, const uint8_t *data, size_t length)
{
    fputs(kind, stdout);
    for (size_t i = 0; i < length; i++)
        printf(" %02X", data[i]);
    fputc('\n', stdout);
    fflush(stdout);
}

} // namespace

int main(int argc, char **argv)
{
    std::string virtualIp;
    unsigned virtualPort = 0;
    bool showTrace = false;
    unsigned knxipPort = 0;
    DeviceIdentity identity = TEST_IDENTITY;
    for (int i = 1; i < argc; i++)
    {
        std::string option = argv[i];
        const char *value = i + 1 < argc ? argv[i + 1] : "";
        unsigned area, line, member;
        if (option == "--trace")
            showTrace = true;
        else if (option == "--knxip")
        {
            if (sscanf(value, "%u", &knxipPort) != 1 || knxipPort == 0 || knxipPort > 65535) usage();
            i++;
        }
        else if (option == "--virtual")
        {
            const char *colon = strrchr(value, ':');
            if (colon == nullptr || sscanf(colon + 1, "%u", &virtualPort) != 1 || virtualPort == 0 || virtualPort > 65535) usage();
            virtualIp.assign(value, colon);
            i++;
        }
        else if (option == "--address" && sscanf(value, "%u.%u.%u", &area, &line, &member) == 3 && area < 16 && line < 16 && member < 256)
        {
            identity._defaultAddress = (uint16_t)(area << 12 | line << 8 | member);
            i++;
        }
        else
            usage();
    }

    // All static: torn down in reverse order, so the device before its chip.
    static TPUart::Emulator::Ncn5120 chip(TPUart::Emulator::Ncn5120::Variant::Ncn5130);
    static TPUart::Emulator::Bus::Local line;
    static TPUart::Emulator::Bus::Tcp tcp((uint16_t)(virtualPort ? virtualPort : 1), virtualPort ? virtualIp.c_str() : "127.0.0.1");
    if (virtualPort)
        tcp.attach(chip, "tpusb");
    else
    {
        line.attach(chip);
        line.setTestAcknowledge(0xCC);
    }

    static TPUart::Interface::Emulator uart(chip);
    TPUart::Timer::instance().setInterval(0); // ticking is done here
    const uint8_t chipId[4] = {0x12, 0x34, 0x56, 0x78};
    static RamFlash flash;
    static Trace trace;
    if (knxipPort)
    {
        static LoopbackSocket socket;
        if (!socket.open((uint16_t)knxipPort))
        {
            fputs("cannot open UDP socket on 127.0.0.1\n", stderr);
            return 1;
        }
        static Device ipDevice(flash);
        static NetworkInfo info = {LoopbackSocket::ADDRESS, ipv4(255, 0, 0, 0), {0x02, 0x54, 0x50, 0x00, 0x00, 0x01}, "tpusb host"};
        static IpServer ipServer(uart, ipDevice, trace, {TPUSB_ACK_GROUPS != 0}, socket,
                                 KnxIpConfig{LoopbackSocket::ADDRESS, ipv4(255, 0, 0, 0), (uint16_t)knxipPort, {0x02, 0x54, 0x50, 0x00, 0x00, 0x01}, "tpusb host"});
        ipDevice.begin(identity, chipId);
        ipDevice.setMode(UsbMode::Network);
        ipDevice.setNetwork(&info);
        ipServer.begin();
        ipServer.hostPresent(true);

        std::thread(readInput).detach();
        bool ipReady = false;
        uint32_t ipTickAt = micros();
        std::string command;
        while (!inputEnded)
        {
            while (nextInput(command))
            {
                uint8_t data[300] = {};
                const char *space = strchr(command.c_str(), ' ');
                const char *argument = space ? space : "";
                bool on = strtol(argument, nullptr, 10) != 0;
                if (command.rfind("BUS ", 0) == 0)
                {
                    size_t length = parseHex(argument, data, sizeof(data));
                    if (virtualPort || !line.injectTelegram(data, (uint16_t)length)) fputs("BUS rejected\n", stderr);
                }
                else if (command.rfind("VOLT ", 0) == 0)
                    line.setBusVoltage(on);
                else if (command.rfind("ACK ", 0) == 0)
                    line.setTestAcknowledge(on ? 0xCC : 0xFF);
                else if (command.rfind("PROG ", 0) == 0)
                    ipDevice.setProgrammingMode(on);
                else
                    fprintf(stderr, "unknown: %s", command.c_str());
            }

            if (micros() - ipTickAt >= 100)
            {
                ipTickAt = micros();
                ipServer.link().tick();
            }
            if (virtualPort) tcp.loop();
            socket.poll(ipServer.receiver());
            ipServer.loop(true);

            if (!ipReady && ipServer.link().connected())
            {
                ipReady = true;
                puts("READY");
                fflush(stdout);
            }
            for (size_t i = 0; i < line.records(); i++)
            {
                const auto *record = line.record(i);
                if (record->_kind == TPUart::Emulator::Bus::Local::RecordKind::Telegram && record->_origin != TPUart::Emulator::Bus::Local::ORIGIN_TEST)
                    print("TP", record->_data, record->_length);
            }
            line.clearRecords();

            if (ipServer.bootloaderDue())
            {
                puts("BOOTLOADER");
                fflush(stdout);
                break;
            }
            if (ipServer.modeSwitchDue())
            {
                printf("MODE %d\n", ipServer.requestedMode() == UsbMode::Network ? 1 : 0);
                fflush(stdout);
                break;
            }

            static char ipTraceLine[Trace::LINE_SIZE];
            while (size_t length = trace.nextLine(ipTraceLine))
                if (showTrace) fwrite(ipTraceLine, 1, length, stderr);
            std::this_thread::yield();
        }
        socket.close();
        if (virtualPort)
            tcp.detach(chip);
        else
            line.detach(chip);
        return 0;
    }
    static Device device(flash);
    static UsbServer server(uart, device, trace, {TPUSB_ACK_GROUPS != 0});
    device.begin(identity, chipId);
    server.begin();
    server.hostPresent(true);

    std::thread(readInput).detach();

    bool ready = false;
    uint32_t tickAt = micros();
    std::string text;
    while (!inputEnded || server.nextReport() != nullptr)
    {
        while (nextInput(text))
        {
            uint8_t data[300] = {};
            const char *space = strchr(text.c_str(), ' ');
            const char *argument = space ? space : "";
            bool on = strtol(argument, nullptr, 10) != 0;
            if (text.rfind("H ", 0) == 0)
            {
                parseHex(argument, data, REPORT_SIZE);
                server.receiveReport(data, micros());
            }
            else if (text.rfind("BUS ", 0) == 0)
            {
                size_t length = parseHex(argument, data, sizeof(data));
                if (virtualPort || !line.injectTelegram(data, (uint16_t)length)) fputs("BUS rejected\n", stderr);
            }
            else if (text.rfind("VOLT ", 0) == 0)
                line.setBusVoltage(on);
            else if (text.rfind("ACK ", 0) == 0)
                line.setTestAcknowledge(on ? 0xCC : 0xFF);
            else if (text.rfind("PROG ", 0) == 0)
                device.setProgrammingMode(on);
            else
                fprintf(stderr, "unknown: %s", text.c_str());
        }

        if (micros() - tickAt >= 100)
        {
            tickAt = micros();
            server.link().tick();
        }
        if (virtualPort) tcp.loop();
        server.loop();

        if (!ready && server.link().connected())
        {
            ready = true;
            puts("READY");
            fflush(stdout);
        }
        if (const uint8_t *report = server.nextReport())
        {
            print("D", report, REPORT_SIZE);
            server.reportSent();
        }
        for (size_t i = 0; i < line.records(); i++)
        {
            const auto *record = line.record(i);
            if (record->_kind == TPUart::Emulator::Bus::Local::RecordKind::Telegram &&
                record->_origin != TPUart::Emulator::Bus::Local::ORIGIN_TEST)
                print("TP", record->_data, record->_length);
        }
        line.clearRecords();

        if (server.modeSwitchDue())
        {
            printf("MODE %d\n", server.requestedMode() == UsbMode::Network ? 1 : 0);
            fflush(stdout);
            break;
        }
        if (server.bootloaderDue())
        {
            puts("BOOTLOADER");
            fflush(stdout);
            break;
        }

        static char traceLine[Trace::LINE_SIZE];
        while (size_t length = trace.nextLine(traceLine))
            if (showTrace) fwrite(traceLine, 1, length, stderr);
        std::this_thread::yield();
    }

    if (virtualPort)
        tcp.detach(chip);
    else
        line.detach(chip);
    return 0;
}

#endif // ARDUINO_ARCH_RP2040
