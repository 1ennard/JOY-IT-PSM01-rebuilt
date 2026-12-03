import struct,sys
d=open(sys.argv[1],'rb').read()
B=0x08007800
def decompress(src,size):
    out=bytearray(); p=src-B
    while len(out)<size:
        t=d[p]; p+=1
        lit=t&7
        if lit==0: lit=d[p]; p+=1
        ln=t>>4
        if ln==0: ln=d[p]; p+=1
        for _ in range(lit-1): out.append(d[p]); p+=1
        if t&8:
            off=d[p]; p+=1
            ln+=2
            s=len(out)-off
            for i in range(ln): out.append(out[s+i])
        else:
            out.extend(b'\0'*ln)
    return bytes(out[:size])
rw=decompress(0x8028924,0x690)
open(sys.argv[2],'wb').write(rw)
print(len(rw))
