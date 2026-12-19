"""Build from the known dual plugin without relinking either BBC child."""
from pathlib import Path
import hashlib, struct, sys, zlib
bbc=Path(sys.argv[1]).read_bytes()
if hashlib.sha256(bbc).hexdigest()!='e129c43a9fc657fa3813c8424ca682ad229625eb77129f14431ab2b7df7bf2a3':
    sys.exit("Expected the tested bbc-auto-20261215 pair")
def check(d,m):
    if struct.unpack_from('<4sHHI',d)!=(b'BAPP',2,152,m) or d[12:60]!=bbc[12:60]:
        sys.exit("Plugin identity mismatch")
    n,c=struct.unpack_from('<II',d,60)
    if n!=len(d) or c!=zlib.crc32(d[:64]+bytes(4)+d[68:]):
        sys.exit("Bad plugin size or CRC")
check(bbc,0x103)
arc=Path('out/arc-child.bin').read_bytes()
check(arc,5)
offset=(len(bbc)+4095)&-4096
if offset!=0xb7000 or offset+len(arc)>0x100000:sys.exit("Unexpected slot layout")
data=bytearray(bbc+bytes(offset-len(bbc))+arc)
struct.pack_into('<I',data,8,0x105)
struct.pack_into('<II',data,60,len(data),0)
struct.pack_into('<I',data,64,zlib.crc32(data))
check(data,0x105)
Path('out/acorn-trio.bin').write_bytes(data)
print('Trio',len(data),'bytes, A3000',len(arc),'bytes, remaining',1048576-len(data))
