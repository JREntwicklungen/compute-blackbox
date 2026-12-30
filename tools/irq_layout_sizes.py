import json,sys
from pathlib import Path
import struct
p=Path(sys.argv[1])
b=(p/"compute.elf").read_bytes()
assert b[:6]==b"\x7fELF\x01\x01"
off=struct.unpack_from("<I",b,32)[0]
size,n,si=struct.unpack_from("<HHH",b,46)
sections=[struct.unpack_from("<10I",b,off+i*size) for i in range(n)]
st=sections[si]
names=b[st[4]:st[4]+st[5]]
d={names[s[0]:names.index(0,s[0])].decode():s[5] for s in sections}
keys=(".ram_text",".fx_pool",".fx_states",".ble",".data",".bss",".noinit")
print(json.dumps({"appBytes":sum(d[k] for k in (".text",".ram_text",".data")),"packageBytes":next(p.glob("*.fwsc")).stat().st_size,**{k:d.get(k,0) for k in keys}}))
