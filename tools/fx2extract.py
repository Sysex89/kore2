#!/usr/bin/env python3
"""Extract FX2 RAM images from kore2usb.sys; write trimmed flat images + a record list."""
import sys
sys.path.insert(0,'/home/pavlos/kore2/tools')
d=open(sys.argv[1],'rb').read()
def chain(off):
    recs=[];p=off
    while True:
        ln=(d[p]<<8)|d[p+1]; a=(d[p+2]<<8)|d[p+3]
        last=bool(ln&0x8000); ln&=0x7fff
        recs.append((a,d[p+4:p+4+ln])); p+=4+ln
        if last: return recs
for name,off in (("kore1_4711",0x9218),("kore2_4712",0xd228)):
    recs=chain(off)
    code=[r for r in recs if r[0]<0xe000]
    top=max(a+len(b) for a,b in code)
    img=bytearray(top)
    for a,b in code: img[a:a+len(b)]=b
    open(f"{sys.argv[2]}/{name}.bin","wb").write(img)
    print(name,"top=0x%x"%top,"records:",[(hex(a),len(b)) for a,b in recs])
