# TinyUSB may be called only through src/TPUsb/UsbPort.cpp, there under the lock (docs/agents/Architecture.md). Searches the sources
# for calls that bypass it and the finished program for the functions of core and
# library that circumvent it or would let the watchdog keep running in the bootloader.
import pathlib
import re
import struct
import subprocess
import tempfile

Import("env")

BYPASS = re.compile(r"\b(Serial\b|hid\.|tud_|TinyUSB|Adafruit_USBD)")

REPLACED = ["TinyUSB_Device_FlushCDC", "TinyUSB_Port_EnterDFU()"]  # src/TPUsb/UsbPort.cpp replaces them


def pointer(symbols, name):
    match = re.search(r"^([0-9a-f]+) [Tt] %s$" % re.escape(name), symbols, re.M)
    return None if match is None else struct.pack("<I", int(match.group(1), 16) | 1)  # Thumb address


# src/TPUsb/UsbPort.cpp answers GET_NTB_PARAMETERS itself (--wrap=netd_control_xfer_cb in platformio.ini): Windows rejects the divisors 1 of the
# library (code 10, hathach/tinyusb PR 3914). The wrap takes effect only if the driver table of TinyUSB points to
# the replacement function. If it silently drops out on a core update, the build should fail, not the device.
def wrapped(symbols, elf, objcopy, env):
    wrap = pointer(symbols, "__wrap_netd_control_xfer_cb")
    real = pointer(symbols, "netd_control_xfer_cb")
    if wrap is None or real is None:
        return ["netd_control_xfer_cb wrap missing in the firmware"]
    # The image in flash (only what is loaded): in the ELF file the addresses would also appear in the debug information.
    with tempfile.TemporaryDirectory() as folder:
        flat = pathlib.Path(folder) / "image.bin"
        subprocess.check_call([objcopy, "-O", "binary", str(elf), str(flat)], env=env["ENV"])
        image = flat.read_bytes()
    problems = []
    if image.count(wrap) < 1:
        problems.append("driver table does not point to __wrap_netd_control_xfer_cb")
    if image.count(real) > 0:
        problems.append("driver table still points to the library netd_control_xfer_cb")
    return problems


def check(source, target, env):
    found = []
    root = pathlib.Path(env.subst("$PROJECT_SRC_DIR"))
    files = [file for file in sorted(root.rglob("*")) if file.suffix in (".cpp", ".h", ".c", ".hpp")]
    allowed = root / "TPUsb" / "UsbPort.cpp"
    if allowed not in files: # moved: otherwise the search could silently run empty
        found.append("src/TPUsb/UsbPort.cpp not found")
    for file in files:
        if file == allowed:
            continue
        for number, line in enumerate(file.read_text(encoding="utf-8").splitlines(), 1):
            if BYPASS.search(line.split("//")[0]):
                found.append("%s:%d" % (file.relative_to(root).as_posix(), number))
    nm = env.subst("$CC").replace("gcc", "nm")
    symbols = subprocess.check_output([nm, "-C", str(target[0])], env=env["ENV"], text=True)
    found += [name + " in the firmware" for name in REPLACED if name in symbols]
    plain = subprocess.check_output([nm, str(target[0])], env=env["ENV"], text=True)
    found += wrapped(plain, target[0], env.subst("$CC").replace("gcc", "objcopy"), env)
    if found:
        print("USB LOCK BYPASSED: " + ", ".join(found))
        return 1
    print("USB lock verified")
    return 0


# Always link ourselves: fetched from the PlatformIO build cache, neither this check nor the creation of the UF2 would run.
env.NoCache("$BUILD_DIR/${PROGNAME}.elf")
env.AddPostAction("$BUILD_DIR/${PROGNAME}.elf", check)
