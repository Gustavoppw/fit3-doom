"""Compile the small Fit3 watch launcher and package its relocations."""
import os
from pathlib import Path
import struct
import subprocess
import zlib

root = Path(__file__).resolve().parent
bin_dir = Path(os.environ["ARM_GNU_BIN"])
out = root / "build"
out.mkdir(exist_ok=True)
obj, elf, raw = (out / name for name in ("launcher.o", "launcher.elf", "launcher.bin"))

def arm(name, *args):
    return subprocess.check_output([bin_dir / ("arm-none-eabi-" + name), *args])

arm("gcc", "-mcpu=cortex-m4", "-mfpu=fpv4-sp-d16", "-mfloat-abi=hard", "-mthumb",
    "-Os", "-ffreestanding", "-fno-builtin", "-fno-tree-loop-distribute-patterns",
    "-fno-stack-protector", "-finput-charset=UTF-8", "-fexec-charset=ISO-8859-1",
    "-mword-relocations", "-fno-pic", "-fno-exceptions", "-ffunction-sections", "-fdata-sections",
    "-I", str(root), "-c", root / "launcher.c", "-o", obj)
arm("ld", "-q", "--gc-sections", "-T", root / "app.ld", "-o", elf, obj)
symbols = {name: int(addr, 16) for addr, _, name in
           (row.split() for row in arm("nm", elf).decode().splitlines() if len(row.split()) == 3)}
arm("objcopy", "-O", "binary", "--only-section=.text", "--only-section=.data", elf, raw)
image = raw.read_bytes().ljust(symbols["__image_end"], b"\0")
section = None
relocations = []
for line in arm("objdump", "-r", elf).decode().splitlines():
    if line.startswith("RELOCATION RECORDS FOR "):
        section = line.split("[", 1)[1].split("]", 1)[0]
    fields = line.split()
    if section in (".text", ".data") and len(fields) >= 3 and fields[1] in ("R_ARM_ABS32", "R_ARM_TARGET1"):
        if section == ".data":
            raise SystemExit("Launcher must have no initialized writable data")
        offset = int(fields[0], 16)
        assert offset % 4 == 0 and offset + 4 <= len(image)
        relocations.append(offset)
header = struct.pack("<4sHHIIIIII", b"F3A1", 1, 0, len(image),
                     symbols["__bss_end"] - len(image), symbols["f3app_main"] & ~1,
                     zlib.crc32(image), len(relocations), 0)
names = b"Doom Engine".ljust(16, b"\0") * 2
table = b"".join(struct.pack("<I", off) for off in sorted(relocations))
(out / "fitdoom.f3a").write_bytes(header + names + image + table)
