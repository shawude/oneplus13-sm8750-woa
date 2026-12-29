"""Build a private, RAM-only PE 01 -> RAM test update (OP13PE02 format). Inputs are opened read-only.

Only literal writes and copies from untouched bytes are accepted. This format is
specific to the two 4 KiB FAT32 images here. Never commit the generated data.
"""
from pathlib import Path
import argparse
import hashlib
import mmap
import struct

ROOT = Path(__file__).resolve().parent
OLD = ROOT/"out"/"pe-offline-01"/"winpe-op13-offline.img"
NEW = ROOT/"out"/"pe-ram-05"/OLD.name
OLD_SHA = "f20bfb65485e9fc564814a5e7f9de5b79b66058f6e2ee40cb0bd21f776c463d1"
SIZE = 1024**3
SECTOR = 4096
WIM = 37433344
OLD_END = WIM+963479725
RECORD = struct.Struct("<III")
HEADER = struct.Struct("<8sII32s32s32s")
LITERAL = 0xffffffff
MAGIC = b"OP13PE02"
LIMIT = 1500*1024

def require(cond, message):
    if not cond:
        raise ValueError(message)

def sha(data):
    return hashlib.sha256(data).digest()

def edits(before,after,offset):
    # Changes outside the appended WIM resources are single runs per sector.
    for i in range(0,len(before),SECTOR):
        a,b=before[i:i+SECTOR],after[i:i+SECTOR]
        if a==b: continue
        first=next(j for j in range(len(a)) if a[j]!=b[j])
        last=next(j for j in range(len(a)-1,-1,-1) if a[j]!=b[j])
        yield offset+i+first,LITERAL,last+1-first

def tail_ops(base,patch,source,destination):
    # WIM uses independent 32 KiB compression chunks. Reuse the existing
    # firmware and lookup table byte-for-byte without parsing the WIM.
    anchors={base[i:i+16]:i for i in range(0,len(base)-15,128)}
    pos=lit=0
    while pos+16<=len(patch):
        src=anchors.get(patch[pos:pos+16])
        if src is None:
            pos+=1
            continue
        start=pos
        while start>lit and src>0 and patch[start-1]==base[src-1]:
            start-=1
            src-=1
        n=pos+16-start
        limit=min(len(base)-src,len(patch)-start)
        while n+4096<=limit and patch[start+n:start+n+4096]==base[src+n:src+n+4096]:
            n+=4096
        while n<limit and patch[start+n]==base[src+n]:
            n+=1
        if n<128:
            pos+=1
            continue
        if start>lit: yield destination+lit,LITERAL,start-lit
        yield destination+start,source+src,n
        pos=lit=start+n
    if lit<len(patch):
        yield destination+lit,LITERAL,len(patch)-lit

def generate(old,new,new_end):
    require(len(old)==len(new)==SIZE and OLD_END<new_end<=SIZE,"Unexpected sizes")
    require(sha(old).hex()==OLD_SHA,"Only the original PE 01 is supported")
    require(old[WIM:WIM+8]==new[WIM:WIM+8]==b"MSWIM\0\0\0","WIM location changed")
    source=OLD_END-64*1024**2
    ops=list(edits(old[:WIM+SECTOR],new[:WIM+SECTOR],0))
    ops.extend(tail_ops(old[source:OLD_END],new[OLD_END:new_end],source,OLD_END))
    delta=bytearray(HEADER.pack(MAGIC,len(ops),SIZE,sha(old[:SECTOR]),bytes.fromhex(OLD_SHA),sha(new)))
    for dst,src,n in ops:
        delta.extend(RECORD.pack(dst,src,n))
        if src==LITERAL: delta.extend(new[dst:dst+n])
    require(len(delta)<=LIMIT,"Delta too big. Check LZX chunk alignment and the source image")
    return bytes(delta)

def apply_delta(ram,delta):
    require(HEADER.size<=len(delta)<=LIMIT,"Bad length")
    magic,count,size,boot,before,after=HEADER.unpack_from(delta)
    require(magic==MAGIC and size==SIZE==len(ram) and 1<=count<=256,"Bad header")
    require(sha(ram[:SECTOR])==boot and sha(ram)==before and before.hex()==OLD_SHA,"Wrong PE 01")
    cursor=HEADER.size
    last=0
    for _ in range(count):
        require(cursor+RECORD.size<=len(delta),"Missing record")
        dst,src,n=RECORD.unpack_from(delta,cursor)
        cursor+=RECORD.size
        require(n and dst>=last and dst+n<=SIZE,"Write outside RAM disk or out of order")
        last=dst+n
        if src==LITERAL:
            require(cursor+n<=len(delta),"Missing literal")
            ram[dst:last]=delta[cursor:cursor+n]
            cursor+=n
        else:
            require(WIM+SECTOR<=src and src+n<=OLD_END<=dst,"Invalid copy")
            ram[dst:last]=ram[src:src+n]
    require(cursor==len(delta) and sha(ram)==after,"RAM PE read-back mismatch")
    return after

def build(dest,old=OLD,new=NEW):
    # ACCESS_COPY cannot propagate changes back to the file.
    with old.open("rb") as a,new.open("rb") as b, \
            mmap.mmap(a.fileno(),0,access=mmap.ACCESS_COPY) as ram, \
            mmap.mmap(b.fileno(),0,access=mmap.ACCESS_READ) as target:
        delta=generate(ram,target,WIM+(new.parent/"boot.wim").stat().st_size)
        digest=apply_delta(ram,delta)
        require(digest==sha(target),"Full disk does not match target")
        require(all(ram[i:i+1048576]==target[i:i+1048576] for i in range(0,SIZE,1048576)),
                "Byte comparison failed")
        print("Verified every byte of the RAM image",digest.hex())
    dest.parent.mkdir(parents=True,exist_ok=True)
    if dest.exists():
        require(dest.read_bytes()==delta,"Refusing to replace a different delta")
    else:
        with dest.open("xb") as stream: stream.write(delta)
    require(dest.read_bytes()==delta,"Delta read-back failed")
    print(dest.name,len(delta),"bytes",HEADER.unpack_from(delta)[1],"records",sha(delta).hex())

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--out",type=Path,default=NEW.parent/"Pe02.delta")
    build(p.parse_args().out)
