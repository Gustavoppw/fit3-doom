"""Cross-build DoomGeneric for the Fit3 and package ARM relocation records."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import re
import struct
import subprocess
import zlib

root = Path(__file__).resolve().parent
src = root / 'doomgeneric' / 'doomgeneric'
out = Path(os.environ.get('FITDOOM_BUILD', root / 'build')).resolve()
out.mkdir(exist_ok=True)
toolchain = Path(os.environ['ARM_GNU_BIN'])

def run(tool, *args):
    result = subprocess.run([str(toolchain / ('arm-none-eabi-' + tool)), *map(str, args)],
                            capture_output=True, text=True)
    if result.returncode:
        raise SystemExit(result.stderr + result.stdout)
    return result.stdout

common = ('-mcpu=cortex-m4', '-mthumb', '-mfloat-abi=soft', '-Os', '-fsigned-char',
          '-fwrapv', '-ffunction-sections', '-fdata-sections', '-fno-pic', '-mword-relocations',
          '-fno-stack-protector', '-ffile-prefix-map=' + str(root) + '=/fitdoom', '-specs=nano.specs', '-D_DEFAULT_SOURCE', '-D_GNU_SOURCE',
          '-DNORMALUNIX', '-DLINUX', '-DCMAP256', '-DFITDOOM_DIRECT_FB', '-DZONE_KIB=' + os.environ.get('FITDOOM_ZONE_KIB', '512'), '-DDOOMGENERIC_RESX=320', '-DDOOMGENERIC_RESY=200',
          '-I' + str(src), '-I' + str(root / 'port'), '-Wno-implicit-function-declaration')
line = next(x for x in (src / 'Makefile').read_text().splitlines() if x.startswith('SRC_DOOM = '))
sources = [src / name.replace('.o', '.c') for name in line.split()[2:] if name != 'doomgeneric_xlib.o']
sources.append(root / 'port/fitdoom.c')

def compile(source):
    obj = out / (source.stem + '.o')
    run('gcc', *common, '-std=gnu11', '-c', source, '-o', obj)
    return obj

with ThreadPoolExecutor(max_workers=6) as pool:
    objects = list(pool.map(compile, sources))
wrapped = ('malloc','free','calloc','realloc','_malloc_r','_free_r','_calloc_r','_realloc_r','exit','I_ZoneBase')
elf = out / 'fitdoom.elf'
run('gcc', *common, '-nostartfiles', '-specs=nosys.specs', '-T', root / 'port/app.ld',
    '-Wl,--gc-sections,--emit-relocs,-Map,' + str(out / 'fitdoom.map'),
    *('-Wl,--wrap=' + name for name in wrapped), *objects, '-lm', '-o', elf)
symbols = {name: int(address, 16) for address, _, name in
           [line.split() for line in run('nm', '-n', elf).splitlines() if len(line.split()) == 3]}
image_size = symbols['__image_end']
bss_size = symbols['__bss_end'] - image_size
image = out / 'fitdoom.bin'
run('objcopy', '-O', 'binary', '--only-section=.text', '--only-section=.data', elf, image)
data = image.read_bytes().ljust(image_size, b'\x00')
types = set()
relocs = set()
section = None
for line in run('objdump', '-r', elf).splitlines():
    header = re.match(r'RELOCATION RECORDS FOR \[(.*)\]', line)
    if header:
        section = header[1]
    fields = line.split()
    if len(fields) < 3 or len(fields[0]) != 8 or not fields[1].startswith('R_ARM_') or section not in ('.text', '.data'):
        continue
    offset, kind, target = fields[:3]
    types.add(kind)
    if kind in ('R_ARM_ABS32','R_ARM_TARGET1') and not target.startswith('*ABS*'):
        relocs.add(int(offset,16) + (symbols.get('__fit_data_base', 0) if section == '.data' else 0))
print('engine image:', image_size, 'B; BSS:', bss_size, 'B; relocation types:', sorted(types))
supported = {'R_ARM_ABS32','R_ARM_TARGET1','R_ARM_THM_CALL','R_ARM_THM_JUMP24',
             'R_ARM_THM_JUMP11','R_ARM_THM_JUMP8','R_ARM_THM_JUMP19',
             'R_ARM_THM_PC8','R_ARM_THM_PC12','R_ARM_REL32','R_ARM_V4BX','R_ARM_NONE'}
if types - supported:
    raise SystemExit('Unsupported relocations: '+str(types-supported))
for offset in relocs:
    assert offset % 4 == 0 and offset <= image_size - 4, offset
    assert struct.unpack_from('<I', data, offset)[0] <= image_size + bss_size, offset
body = data + b''.join(struct.pack('<I', r) for r in sorted(relocs))
header = struct.pack('<4s6I', b'F3D1', image_size, bss_size, symbols['f3app_main'] & ~1,
                     len(relocs), zlib.crc32(body), 0)
(out / 'fitdoom.f3d').write_bytes(header + body)
print('packed:', len(header+body), 'B; relocations:', len(relocs))
