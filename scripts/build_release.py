# Puts the release together, structured like the releases of the other OpenKNX devices (OGM-Common).
#
#   python scripts/build_release.py <folder with the .uf2 files>     result: release/tpusb-<Release|Beta>-<version>.zip
#
# "Release" as soon as CHANGELOG.md has a section with a date for the version from library.json, before that "Beta".
import json
import pathlib
import re
import sys
import zipfile

DEVICES = ["OpenKNX UP1", "OpenKNX PiPico BCU Connector"]
DATA = ["common.ps1", "upload-firmware.ps1", "bootloader.ps1", "mode.ps1"]

root = pathlib.Path(__file__).resolve().parent.parent
firmware = pathlib.Path(sys.argv[1])
version = json.loads((root / "library.json").read_text(encoding="utf-8"))["version"]
changelog = (root / "CHANGELOG.md").read_text(encoding="utf-8")
released = re.search(r"^## %s: \d" % re.escape(version), changelog, re.M)


def script(text):
    return text.replace("\r\n", "\n").replace("\n", "\r\n")


files = {
    "add-interface-to-ets.ps1": root / "tools" / "add-interface-to-ets.ps1",
    "Readme-Release.txt": root / "scripts" / "Readme-Release.txt",
    "CHANGELOG.md": root / "CHANGELOG.md",
    "LICENSE": root / "LICENSE",
}
files.update({"data/" + name: root / "tools" / name for name in DATA})

target = root / "release" / ("tpusb-%s-%s.zip" % ("Release" if released else "Beta", version))
target.parent.mkdir(exist_ok=True)
with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED) as package:
    for name, source in files.items():
        package.writestr(name, script(source.read_bytes().decode("utf-8")).encode("utf-8"))
    for device in DEVICES:
        folder = "Firmware/%s/" % device
        package.write(firmware / (device + ".uf2"), folder + device + ".uf2")
        package.writestr(
            folder + "USB-Upload-Firmware.ps1",
            script('& "$PSScriptRoot\\..\\..\\data\\upload-firmware.ps1" "$PSScriptRoot\\%s.uf2"\nexit $LASTEXITCODE\n' % device),
        )
print(target)
