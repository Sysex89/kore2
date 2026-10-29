#!/usr/bin/env python3
"""Scan a binary for FX2 boot-record chains (C2-style: [len16][addr16][data]...,
terminated by 80 01 E6 00 ..) and print/extract them. Read-only analysis."""
import sys, struct

def chain_at(d, off):
    """Parse records starting at off (first record header). Returns (records, end) or None."""
    recs=[]; p=off
    while True:
        if p+4>len(d): return None
        ln=(d[p]<<8)|d[p+1]; addr=(d[p+2]<<8)|d[p+3]
        if ln & 0x8000:           # last record flag
            ln&=0x7fff
            if p+4+ln>len(d): return None
            recs.append((addr,d[p+4:p+4+ln],True)); return recs,p+4+ln
        if ln==0 or ln>0x4000 or p+4+ln>len(d): return None
        recs.append((addr,d[p+4:p+4+ln],False)); p+=4+ln

def main():
    d=open(sys.argv[1],'rb').read()
    out=sys.argv[2] if len(sys.argv)>2 else None
    seen=0
    for off in range(len(d)-8):
        # first record at addr 0 containing LJMP (02) vectors
        if d[off:off+4]==b'\x00\x06\x00\x00' and d[off+4]==0x02:
            r=chain_at(d,off)
            if not r: continue
            recs,end=r
            tot=sum(len(x[1]) for x in recs)
            print(f"chain @0x{off:x}..0x{end:x}: {len(recs)} records, {tot} data bytes, last-flag={recs[-1][2]}")
            for a,b,l in recs[:6]+[("...",b'',0)] if len(recs)>6 else recs:
                if a=="...": print("   ..."); continue
                print(f"   addr=0x{a:04x} len={len(b)}")
            for a,b,l in recs[-3:]:
                print(f"   tail addr=0x{a:04x} len={len(b)} {b[:8].hex()}")
            if out:
                # flatten to a RAM image
                img=bytearray(0x4000)
                for a,b,l in recs: img[a:a+len(b)]=b
                open(f"{out}_{off:x}.bin",'wb').write(bytes(img[:max(a+len(b) for a,b,l in recs)]))
            seen+=1
    print("chains found:",seen)
main()
