"""Verify the Leesti test container and each machine header."""
import hashlib
from pathlib import Path
import struct
import sys
import zlib

from argparse import ArgumentParser

parser = ArgumentParser(description=__doc__)
parser.add_argument("package", type=Path)
parser.add_argument("--source-rebuild", action="store_true")
args = parser.parse_args()
data = args.package.read_bytes()
expected = '54229f2145f329f4cb164094a80d016b94b270d77153dc3c825ef291248f5db6'
for offset, machine, end in ((0, 0x105, len(data)), (4096, 3, 421888),
                             (421888, 1, 0xb7000), (0xb7000, 5, len(data))):
    size, crc = struct.unpack_from('<II', data, offset + 60)
    child = data[offset:offset + size]
    if size < 152 or offset + size > end or child[12:60] != data[12:60]:
        sys.exit(f'Invalid bounds or identity at {offset:#x}')
    if struct.unpack_from('<4sHHI', child) != (b'BAPP', 2, 152, machine):
        sys.exit(f'Unexpected header at {offset:#x}')
    if zlib.crc32(child[:64] + bytes(4) + child[68:]) != crc:
        sys.exit(f'CRC mismatch at {offset:#x}')
if len(data) != 840956 or hashlib.sha256(data[0xb7000:]).hexdigest() != '3d06fab7f44268fd1cd205f90443564b05eb831f70d8cc2d90d775f1ece51a93':
    sys.exit('Unexpected length or A3000 payload')
print('Package SHA-256', hashlib.sha256(data).hexdigest())
if not args.source_rebuild and hashlib.sha256(data).hexdigest() != expected:
    sys.exit('Package differs from Leesti test')
print('Verified Master, Model B and A3000 headers and CRCs')
