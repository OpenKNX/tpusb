# Windows: Bus::Tcp of the TPUART library needs the socket library.
import sys

Import("env")

if sys.platform == "win32":
    env.Append(LIBS=["ws2_32"])

# The NCM class of TinyUSB (class/net/ncm_device.c) is compiled on the PC for test_ncm.cpp if the library of the
# core is installed. Its headers come after the own ones in the search path (-idirafter).
import os

library = os.path.join(os.path.expanduser("~"), ".platformio", "packages", "framework-arduinopico", "libraries", "Adafruit_TinyUSB_Arduino", "src")
source = os.path.join(library, "class", "net", "ncm_device.c")
if os.path.exists(source):
    env.Append(CCFLAGS=["-idirafter", library])
    env.Append(CPPDEFINES=[("NCM_SRC", env.StringifyMacro(source.replace("\\", "/")))])

# Guard: the tpuart version in library.json and platformio.ini and the version in CHANGELOG.md must not diverge
# (maintained together, see docs/agents/Build.md "Version and dependencies").
import json
import re

root = env.subst("$PROJECT_DIR")


def read(name):
    with open(os.path.join(root, name), encoding="utf-8") as handle:
        return handle.read()


ini_tags = set(re.findall(r"OpenKNX/tpuart#(\S+)", read("platformio.ini")))
library = json.loads(read("library.json"))
json_tags = set(re.findall(r"OpenKNX/tpuart#(\S+)", library.get("dependencies", {}).get("TPUart", "")))
changelog = re.search(r"^## (\d+(?:\.\d+)*): (.+)", read("CHANGELOG.md"), re.MULTILINE)
problems = []
if ini_tags != json_tags or len(ini_tags) != 1:
    problems.append("tpuart version differs: platformio.ini %s, library.json %s" % (sorted(ini_tags), sorted(json_tags)))


def number(version):
    return [int(part) for part in version.split(".")]


# As long as the first section is "unreleased", library.json may carry a lower test version.
if changelog is None:
    problems.append("CHANGELOG.md has no section with a version")
elif changelog.group(1) != library["version"] and not (
    changelog.group(2).strip() == "unreleased" and number(library["version"]) < number(changelog.group(1))
):
    problems.append("library.json version %s does not match the first section of CHANGELOG.md" % library["version"])
if problems:
    sys.stderr.write("\n".join("error: " + problem for problem in problems) + "\n")
    env.Exit(1)
