import struct
# FH2 bundle ("Grub" 1.0): header 16 bytes (tag, ver u16 maj/min? , blob count u16, header size, total size), then
# blob headers 24 bytes each: tag, verMaj u8, verMin u8, metadata count u16, metadata offset, data offset, csize, usize
def parse(d):
    tag, vmaj, vmin, n, hsize, total = struct.unpack_from('<4sBBHII', d, 0)
    blobs = []
    for i in range(n):
        o = 16 + i * 24
        t, ma, mi, mc, mo, do, cs, us = struct.unpack_from('<4sBBHIIII', d, o)
        blobs.append(dict(tag=t[::-1].decode('latin1'), ver=(ma, mi), mcount=mc, moff=mo, doff=do, csize=cs, usize=us))
    return dict(tag=tag, ver=(vmaj, vmin), n=n, hsize=hsize, total=total, blobs=blobs)

def blobs_raw(d):
    """[(tag4 bytes, maj, min, [(mtag, sv, mdata)], data)] of a Grub bundle"""
    b=parse(d); out=[]
    for i,x in enumerate(b['blobs']):
        o=16+i*24; mc=x['mcount']; mo=x['moff']; metas=[]
        for k in range(mc):
            h=mo+k*8; sv=struct.unpack_from('<H',d,h+4)[0]; rel=struct.unpack_from('<H',d,h+6)[0]
            metas.append((d[h:h+4],sv,d[h+rel:h+rel+(sv>>4)]))
        out.append((d[o:o+4],x['ver'][0],x['ver'][1],metas,d[x['doff']:x['doff']+x['csize']]))
    return out

def write(head6, blobs):
    """a Grub bundle: head6 = the first 6 bytes (tag, version); as hw_convert writes them"""
    n=len(blobs); meta_start=16+n*24; meta=bytearray(); moffs=[]
    for tag,ma,mi,metas,data in blobs:
        moffs.append(meta_start+len(meta)); hdr=bytearray(8*len(metas)); body=bytearray(); at=8*len(metas)
        for h,(mt,sv,md) in enumerate(metas):
            hdr[h*8:h*8+4]=mt; struct.pack_into('<HH',hdr,h*8+4,(len(md)<<4)|(sv&15),at+len(body)-h*8); body+=md
        meta+=hdr+body
    al=lambda x:(x+3)&~3
    hsize=al(meta_start+len(meta)); pos=hsize; doffs=[]
    for b in blobs: doffs.append(pos); pos=al(pos+len(b[4]))
    f=bytearray(pos); f[0:6]=head6; struct.pack_into('<HII',f,6,n,hsize,pos)
    for i,(tag,ma,mi,metas,data) in enumerate(blobs):
        o=16+i*24; f[o:o+4]=tag; f[o+4]=ma; f[o+5]=mi
        struct.pack_into('<HIIII',f,o+6,len(metas),moffs[i],doffs[i],len(data),len(data)); f[doffs[i]:doffs[i]+len(data)]=data
    f[meta_start:meta_start+len(meta)]=meta
    return bytes(f)
