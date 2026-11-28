"""Wrap the built engine in a single App Hub package, using the Fit3 toolkit."""
import argparse
from pathlib import Path
import struct
import sys
import tempfile

from PIL import Image, ImageDraw, ImageFont
import numpy as np

root = Path(__file__).resolve().parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("toolkit", type=Path, help="path to a fit3-toolkit checkout")
parser.add_argument("--version", type=int, default=11, help="release number for in-place upgrades")
args = parser.parse_args()
if not 1 <= args.version <= 999_999_999:
    parser.error("--version must be between 1 and 999999999")
app_name = f"Doom Engine V{args.version}"
toolkit = args.toolkit.resolve() / "src"
sys.path[:0] = [str(toolkit / sub) for sub in ("f3x", "watch", "assets")]
import f3x
import mkicon

def make_font(destination):
    font = ImageFont.truetype("DejaVuSansMono.ttf", 10)
    with destination.open("w") as header:
        print("static const u8 light_font[95][12] = {", file=header)
        for code in range(32, 127):
            glyph = Image.new("1", (8, 12))
            ImageDraw.Draw(glyph).text((1, 0), chr(code), font=font, fill=1)
            rows = [sum(1 << x for x in range(8) if glyph.getpixel((x, y))) for y in range(12)]
            print("    {%s}," % ", ".join(map(str, rows)), file=header)
        print("};", file=header)

module = (root / "build/fitdoom.f3d").read_bytes()
if module[:4] != b"F3D1":
    raise SystemExit("Run build-engine.py first.")
crc, = struct.unpack_from("<I", module, 20)
with tempfile.TemporaryDirectory() as temp:
    directory = Path(temp)
    make_font(directory / "lightfont.h")
    (directory / "engine-crc.h").write_text(
        f'#define ENGINE_CRC 0x{crc:08x}u\n#define DOOM_APP_NAME "{app_name}"\n'
    )
    image, app_off, relocs = f3x.compile_app(str(root / "f3x/launcher.c"), temp, (temp,))
with Image.open(root / "f3x/doom-logo.png") as logo:
    rgba = np.asarray(logo.convert("RGBA").resize((64, 64), Image.Resampling.LANCZOS), dtype=int)
icon = mkicon.encode_indexed4(rgba[..., :3], rgba[..., 3])
package = bytearray(f3x.pack(app_name, image, app_off, relocs, icon))
f3x.parse(package)
package[52:56] = b"F3DX"
package.extend(module)
out = root / "build/fitdoom.f3x"
out.write_bytes(package)
print(f"{out.name}: {len(package)} bytes, including a {len(image)}-byte App Hub launcher")
