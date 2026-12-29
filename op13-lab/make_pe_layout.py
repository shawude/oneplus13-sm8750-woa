"""Derive a private FAT metadata template strictly from the pinned PE 01.
No phone access. Never include a file payload in the template.
"""
import struct
import mmap
import make_ram_delta as m

DIRS=(2,4,191,192,2146,2921,2922,3685,3686,5022,5023,5038,8530,8596)
S=m.SECTOR
LAST=243821

def layout(image):
    m.require(len(image)==m.SIZE and m.sha(image).hex()==m.OLD_SHA,"Not the exact PE 01")
    fat=struct.unpack_from("<262144I",image,32*S)
    m.require(image[32*S:288*S]==image[288*S:544*S],"FAT copies differ")
    m.require(fat[0]==0xffffff8 and fat[1]==0xfffffff and not fat[3],"FAT reserved")
    ends=[j for j,v in enumerate(fat) if j>=2 and v==0xfffffff]
    m.require(ends[-1]==LAST and len(ends)==66 and all(fat[d]==0xfffffff for d in DIRS),"Unexpected chains")
    m.require(all(fat[j]==(0 if j==3 or j>LAST else 0xfffffff if j in ends else j+1)
                  for j in range(2,len(fat))),"Chain layout")
    m.require(not any(image[545*S:546*S]) and not any(image[m.OLD_END:]),"Unused region not empty")
    m.require(image[S:2*S]==image[7*S:8*S],"FSInfo copies differ")
    code=["// Generated PE 01 metadata. Keep this header local.",
          "STATIC CONST UINT32 mEnds[] = {"+",".join(map(str,ends))+"};"]
    def array(name,raw):
        code.append("STATIC CONST UINT8 "+name+"[] = {")
        for i in range(0,len(raw),32):code.append("  "+",".join(map(str,raw[i:i+32]))+",")
        code.append("};")
    array("mBaseHash",bytes.fromhex(m.OLD_SHA))
    array("mWimHash",m.sha(image[m.WIM:m.OLD_END]))
    fix=[]
    for sector in (1,7)+tuple(542+d for d in DIRS):
        name="mMeta"+str(sector)
        array(name,image[sector*S:(sector+1)*S].rstrip(b'\0'))
        fix.append("  {"+str(sector)+",sizeof ("+name+"),"+name+"},")
    code+=["STATIC CONST PE_METADATA mMetadata[] = {",*fix,"};"]
    return ("\n".join(code)+"\n").encode("ascii")

def build(dest=m.NEW.parent/"Pe01Meta.h"):
    with m.OLD.open("rb") as f,mmap.mmap(f.fileno(),0,access=mmap.ACCESS_READ) as im:
        metadata=layout(im)
    if dest.exists():m.require(dest.read_bytes()==metadata,"Conflicting PE metadata template")
    else:
        with dest.open("xb") as o:o.write(metadata)
    print("Verified PE 01, generated",dest.name,len(metadata))
if __name__=="__main__":build()
