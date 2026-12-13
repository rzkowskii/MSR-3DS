"""Owner registration atlas compositing; no bundled glyph or image data."""
import re
import struct

def read_atlas(data):
    if len(data)<18: raise ValueError('truncated plate atlas')
    ident,cmap,kind=struct.unpack_from('<3B',data)
    w,h,bits,flags=struct.unpack_from('<HHBB',data,12)
    if (ident,cmap,kind,w,h,bits)!=(0,0,2,64,66,24) or flags&0x10:
        raise ValueError('unsupported registration atlas TGA')
    if len(data)<18+w*h*3: raise ValueError('truncated registration pixels')
    words=[]
    for y in range(h):
        sy=y if flags&0x20 else h-1-y
        for x in range(w):
            b,g,r=struct.unpack_from('<3B',data,18+(sy*w+x)*3)
            words.append((r>>3)<<11|(g>>2)<<5|b>>3)
    return words

def registration(data,identity):
    for block in data.decode('latin1').split('[CAR]')[1:]:
        ident=re.search(r'^Ident\s*=\s*(\S+)\s*$',block,re.M)
        if ident and ident[1]==identity:
            plate=re.search(r'^RegPlate\s*=\s*(\S+)\s*$',block,re.M)
            if not plate: break
            return plate[1]
    raise ValueError('selected car has no registration definition')

def compose(words,text,vertical=3):
    if len(words)!=64*66 or not 0<=vertical<=6: raise ValueError('invalid plate atlas')
    if len(text)>8 or any(c not in ' ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789' for c in text):
        raise ValueError('unsupported registration text')
    result=list(words[:64*16]);font=words[64*16:]
    glyphs=[]
    for char in text:
        if char==' ':glyphs.append((None,3));continue
        index=ord(char)-ord('A') if char.isalpha() else ord(char)-ord('0')+26
        col,row=index%9,index//9
        right=next((x for x in range(6,-1,-1)
                    if any(font[(row*10+y)*64+col*7+x]!=65535 for y in range(10))),-1)
        glyphs.append(((col,row),right+2))
    x=(64-sum(width for _,width in glyphs))//2
    for glyph,width in glyphs:
        if glyph:
            col,row=glyph
            for dx in range(width-1):
                for dy in range(10):
                    pixel=font[(row*10+dy)*64+col*7+dx]
                    if pixel!=65535:result[(vertical+dy)*64+x+dx]=pixel
        x+=width
    return struct.pack('<1024H',*result)

def rgba(pixels):
    result=bytearray()
    for (word,) in struct.iter_unpack('<H',pixels):
        r,g,b=word>>11,(word>>5)&63,word&31
        result.extend((r<<3|r>>2,g<<2|g>>4,b<<3|b>>2,255))
    return result
