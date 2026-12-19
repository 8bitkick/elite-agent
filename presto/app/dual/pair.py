"""Pack two relocated BAPP images for the dual BBC loader in one 1 MiB slot."""
import re
import struct
import subprocess
import sys
import zlib
from pathlib import Path

SLOT = 0x10E00000
ALIGN = 4096
HEADER = 152
PAIR = 0x103


def crc(image):
    return zlib.crc32(image[:64] + bytes(4) + image[68:])


def word(image, offset):
    return struct.unpack_from('<I', image, offset)[0]


def check(condition, message):
    if not condition:
        raise ValueError(message)


def child(directory, model, base, version):
    part = directory / 'elite-agent'
    image = part.with_suffix('.bin').read_bytes()
    check(image[:12] == struct.pack('<4sHHI', b'BAPP', 2, HEADER, model), 'wrong child header')
    check(image[12:36].rstrip(b'\0') == b'elite-agent', 'wrong name')
    check(image[36:60].rstrip(b'\0') == version.encode(), 'wrong version')
    check(word(image, 60) == len(image) and word(image, 64) == crc(image), 'bad size or CRC')
    check(not any(image[84:128]), 'paired plugins cannot embed a disc')
    raw = part.with_suffix('.elf.bin').read_bytes()
    check(image[:60] + bytes(8) + image[68:] == raw, 'image differs from linked payload')
    symbols = subprocess.check_output(
        ['arm-none-eabi-nm', '--defined-only', part.with_suffix('.elf')], text=True)
    addr = {name: int(value, 16) for value, name in
            re.findall(r'^([0-9a-f]+) . (\S+)$', symbols, re.M)}
    check(addr['app_header'] == base and addr['__app_end'] == base + len(image),
          'wrong link address')
    check(word(image, 148) == addr['__app_ram_base'], 'wrong RAM base')
    layout = (addr['__app_data_load'], addr['__app_data_size'], addr['__app_bss_size'], 3072)
    check(struct.unpack_from('<IIII', image, 68) == layout, 'wrong RAM layout or stack')
    check(layout[0] + layout[1] == base + len(image), 'wrong end of data')
    functions = ('elite_boot_image', 'elite_init', 'elite_frame', 'elite_command', 'elite_program_json')
    for i, name in enumerate(functions):
        pointer = word(image, 128 + 4 * i)
        if i == 0 and model == 1:
            check(pointer == 0, 'unexpected Model B splash')
        else:
            check(pointer == (addr[name] | 1) and base + HEADER <= addr[name] < layout[0],
                  'wrong entry point for ' + name)
    return image


def main(directory, version):
    package = bytearray(ALIGN)
    for model, name in [(3, 'master'), (1, 'beeb')]:
        package.extend(b'\xff' * (-len(package) % ALIGN))
        image = child(directory / name, model, SLOT + len(package), version)
        if model == 3:
            package[12:60] = image[12:60]
        else:
            check(image[12:60] == package[12:60], 'inconsistent plugin identities')
        package.extend(image)
    check(len(package) <= 1024 * 1024, 'plugin exceeds the slot')
    struct.pack_into('<4sHHI', package, 0, b'BAPP', 2, HEADER, PAIR)
    struct.pack_into('<I', package, 60, len(package))
    struct.pack_into('<I', package, 64, crc(package))
    output = directory / 'elite-agent.bin'
    output.write_bytes(package)
    print(f'{output} ({len(package)} bytes, CRC {word(package, 64):08x})')


if __name__ == '__main__':
    main(Path(sys.argv[1]), sys.argv[2])
